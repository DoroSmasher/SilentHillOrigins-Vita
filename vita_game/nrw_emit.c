/* NRW WP0: native units (nrw.h). The unit's working state and touch marks,
 * the live route into ngu (ngu_emit_draw), the compare side stream, declared
 * exits, and the weak WP1-WP4 stubs.
 *
 * Side stream: a compare unit records into an arena of its own. Nothing of
 * ngu changes (lists, current blocks, frozen copies, caches, stats): the guest
 * subtree runs right after it and must see ngu exactly as without the native
 * pass. So the side stream reads the gates, the vertex cache and the image
 * cache without side effects (ngu_gates, ngu_vcache_peek, ngu_image_peek) and
 * simulates the one gate with state, the fog mask scope's "first draw per
 * publication", on a local copy. Blocks are stored once per distinct content
 * (hash, then memcmp); every vertex and index payload is copied (validated by
 * ngu_emit_check: max index below the vertex count, bytes a whole number of
 * vertices), shared host payloads are referenced. */
#include "nrw.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <stdio.h>
#include <stdlib.h>

#define NRW_SIDE_RECS 512u
#define NRW_SIDE_ARENA (2u << 20)
#define NRW_SIDE_HASH 256u   /* distinct block contents per unit */
struct nrw_side {
    ngu_record rec[NRW_SIDE_RECS];
    nrw_meta meta[NRW_SIDE_RECS];
    uint32_t n;
    uint8_t *arena; uint32_t used, cap;
    uint32_t overflow;
    struct { uint32_t hash, off; uint8_t blk, used; } blk[NRW_SIDE_HASH];
    ngu_gate gate;
    uint32_t dedup;
};
static nrw_side nrw_side_one;
static const uint32_t NRW_BLK_OFF[NGU_BLKS] = { offsetof(nrw_state, x), offsetof(nrw_state, v), offsetof(nrw_state, l),
                                               offsetof(nrw_state, t), offsetof(nrw_state, r) };
static const uint32_t NRW_BLK_SIZE[NGU_BLKS] = { sizeof(ngu_xform), sizeof(ngu_view), sizeof(ngu_light_block),
                                                sizeof(ngu_texture), sizeof(ngu_raster) };

static int nrw_side_ready(nrw_side *S){
    if (S->arena) return 1;
    S->arena = malloc(NRW_SIDE_ARENA);
    S->cap = S->arena ? NRW_SIDE_ARENA : 0;
    return S->arena != NULL;
}
static void nrw_side_reset(nrw_side *S){
    S->n = 0; S->used = 0; S->overflow = 0; S->dedup = 0;
    memset(S->blk, 0, sizeof S->blk);
    ngu_gates(&S->gate);
}
static void *nrw_side_alloc(nrw_side *S, uint32_t bytes){
    const uint64_t need = ((uint64_t)bytes + 15u) & ~15ull;
    if (!S->arena || S->used > S->cap || need > S->cap - S->used) { S->overflow++; return NULL; }
    void *p = S->arena + S->used; S->used += (uint32_t)need;
    return p;
}
static uint32_t nrw_fnv(const void *p, uint32_t n){
    const uint8_t *b = p; uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}
static const void *nrw_side_block(nrw_side *S, int b, const void *src){
    const uint32_t n = NRW_BLK_SIZE[b], h = nrw_fnv(src, n) ^ (uint32_t)b * 0x9E3779B9u;
    for (uint32_t k = 0, i = h & (NRW_SIDE_HASH - 1u); k < NRW_SIDE_HASH; k++, i = (i + 1u) & (NRW_SIDE_HASH - 1u)) {
        if (!S->blk[i].used) {
            void *p = nrw_side_alloc(S, n);
            if (!p) return NULL;
            memcpy(p, src, n);
            S->blk[i].used = 1; S->blk[i].blk = (uint8_t)b; S->blk[i].hash = h; S->blk[i].off = (uint32_t)((uint8_t *)p - S->arena);
            return p;
        }
        if (S->blk[i].hash == h && S->blk[i].blk == b && !memcmp(S->arena + S->blk[i].off, src, n)) { S->dedup++; return S->arena + S->blk[i].off; }
    }
    S->overflow++;
    return NULL;
}
static int nrw_side_emit(nrw_unit *u, const nrw_draw *d){
    nrw_side *S = u->side;
    const void *ip; uint32_t vb, ib;
    if (!ngu_emit_check(d, &ip, &vb, &ib)) return NGU_EMIT_FAIL;
    /* the gates of ngu_draw_array, on the snapshot taken at unit open */
    if (S->gate.in_clear) return NGU_EMIT_GATED;
    if (S->gate.mask_scope && !S->gate.grab_on) {
        if (!S->gate.mask_open) return NGU_EMIT_GATED;
        S->gate.mask_open = 0;   /* this draw is the one kept */
    }
    if (S->n >= NRW_SIDE_RECS) { S->overflow++; return NGU_EMIT_FAIL; }
    ngu_record *r = &S->rec[S->n];
    memset(r, 0, sizeof *r); r->kind = NGU_REC_DRAW;
    for (int b = 0; b < NGU_BLKS; b++)
        if (!(r->blk[b] = nrw_side_block(S, b, (const uint8_t *)&u->s + NRW_BLK_OFF[b]))) return NGU_EMIT_FAIL;
    if (S->gate.grab_on) r->copy[0] = NGU_GRAB_MARK;
    r->prim = (uint8_t)(d->prim & 7u); r->vtype = d->vtype & 0xFFFFFFu; r->count = d->count;
    r->vaddr = d->vaddr & 0x0FFFFFFFu; r->iaddr = d->iaddr & 0x0FFFFFFFu;
    const void *vp = d->vsrc == NRW_SRC_HOST ? d->vertices : psp_mem_read_ptr(r->vaddr, vb);
    if (!vp) return NGU_EMIT_FAIL;
    if (d->vsrc == NRW_SRC_HOST && d->vertex_version) { r->vertex_data = vp; r->vertex_version = d->vertex_version; }
    else {
        void *p = nrw_side_alloc(S, vb);
        if (!p) return NGU_EMIT_FAIL;
        memcpy(p, vp, vb); r->vertex_data = p;
        if (d->vsrc == NRW_SRC_GUEST) (void)ngu_vcache_peek(r->vaddr, vb, &r->vertex_version);
    }
    r->vertex_bytes = vb; r->index_bytes = ib;
    if (ib) {
        void *p = nrw_side_alloc(S, ib);
        if (!p) return NGU_EMIT_FAIL;
        memcpy(p, ip, ib); r->index_data = p;
    }
    ngu_image_ref im;
    const int named = ngu_image_peek(&u->s.t, &u->s.r, r->vtype, &im);
    r->texture_data = im.data; r->texture_bytes = im.bytes; r->texture_version = im.version;
    S->meta[S->n][0] = d->mesh; S->meta[S->n][1] = d->material; S->meta[S->n][2] = d->raster;
    S->meta[S->n][3] = named ? NRW_META_TEXTURE : 0u;
    S->n++;
    return NGU_EMIT_OK;
}

/* ---- units ---------------------------------------------------------------- */
void nrw_unit_open(nrw_unit *u, uint32_t kind, const nrw_ids *ids, int plan){
    u->abi = NRW_ABI; u->kind = kind; u->plan = plan;
    if (ids) u->ids = *ids; else memset(&u->ids, 0, sizeof u->ids);
    ngu_state_snapshot(&u->s, NULL, NULL);
    memset(u->touch, 0, sizeof u->touch);
    u->dirty = NRW_BLK_ALL; u->emitted = u->gated = u->failed = 0;
    u->exit.nw = u->exit.nc = u->exit.used = u->exit.overflow = 0;
    u->side = NULL;
    if (plan == NRW_PLAN_COMPARE) {
        nrw_side *S = &nrw_side_one;
        if (!nrw_side_ready(S)) S->overflow++;
        nrw_side_reset(S);
        if (!S->arena) S->overflow = 1;
        u->side = S;
    }
}
int nrw_emit(nrw_unit *u, const nrw_draw *d){
    const int rc = u->side ? nrw_side_emit(u, d) : ngu_emit_draw(d, &u->s, u->dirty);
    if (rc == NGU_EMIT_OK) { u->emitted++; u->dirty = 0; }
    else if (rc == NGU_EMIT_GATED) u->gated++;
    else u->failed++;
    return rc;
}
static int nrw_exit_put(nrw_exit *x, nrw_exit_item *items, uint32_t *n, uint32_t max, uint32_t addr, const void *src, uint32_t bytes, int cls){
    const uint32_t need = (bytes + 3u) & ~3u;
    if (*n >= max || !src || !bytes || x->used > NRW_EXIT_BYTES || need > NRW_EXIT_BYTES - x->used) { x->overflow++; return 0; }
    nrw_exit_item *w = &items[(*n)++];
    w->addr = addr; w->bytes = bytes; w->off = x->used; w->cls = (uint32_t)cls;
    memcpy(x->data + x->used, src, bytes); x->used += need;
    return 1;
}
int nrw_exit_guest(nrw_unit *u, uint32_t addr, const void *src, uint32_t bytes, int cls){
    return nrw_exit_put(&u->exit, u->exit.w, &u->exit.nw, NRW_EXIT_WRITES, addr, src, bytes, cls);
}
int nrw_exit_cpu(nrw_unit *u, uint32_t offset, const void *src, uint32_t bytes, int cls){
    if (offset > sizeof(psp_cpu_state) || bytes > sizeof(psp_cpu_state) - offset) { u->exit.overflow++; return 0; }
    return nrw_exit_put(&u->exit, u->exit.c, &u->exit.nc, NRW_EXIT_CPU, offset, src, bytes, cls);
}
const ngu_record *nrw_side_records(const nrw_unit *u, uint32_t *n){
    if (!u->side) { *n = 0; return NULL; }
    *n = u->side->n; return u->side->rec;
}
const nrw_meta *nrw_side_meta(const nrw_unit *u){ return u->side ? (const nrw_meta *)u->side->meta : NULL; }
uint32_t nrw_side_overflow(const nrw_unit *u){ return u->side ? u->side->overflow : 0u; }

/* NRW_GUEST_WRITE_BEGIN: the only guest and psp_cpu stores of nrw_*.c
 * (tests/nrw_lint.py allows them here and nowhere else). Live units only. */
int nrw_unit_commit(nrw_unit *u){
    if (u->plan != NRW_PLAN_LIVE || u->side) return 0;
    ngu_state_apply(&u->s, u->touch);
    for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        if (psp_mem_write_block(w->addr, u->exit.data + w->off, w->bytes)) u->failed++;
    }
    for (uint32_t i = 0; i < u->exit.nc; i++) {
        const nrw_exit_item *c = &u->exit.c[i];
        memcpy((uint8_t *)&psp_cpu + c->addr, u->exit.data + c->off, c->bytes);
    }
    return 1;
}
/* NRW_GUEST_WRITE_END */

/* ---- WP1-WP4 until they land: the guest runs ------------------------------ */
#ifndef NRW_NO_STUBS
#define NRW_WEAK __attribute__((weak))
NRW_WEAK int nrw_material_read(uint32_t material, uint32_t mesh_flags, uint32_t rw_flags, nrw_material *out){
    (void)material; (void)mesh_flags; (void)rw_flags; if (out) { memset(out, 0, sizeof *out); out->flags = NRW_MAT_UNSUPPORTED; } return NRW_FALLBACK;
}
NRW_WEAK int nrw_material_bind(nrw_unit *u, const nrw_material *m, uint32_t mesh_flags, const nrw_lightset *ls){ (void)u; (void)m; (void)mesh_flags; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_mesh_begin(nrw_unit *u, uint32_t mesh_flags, const nrw_lightset *ls){ (void)u; (void)mesh_flags; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_mesh_end(nrw_unit *u, const nrw_material *last, uint32_t mesh_flags, const nrw_lightset *ls){ (void)u; (void)last; (void)mesh_flags; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_lights_gather(const nrw_unit_info *info, nrw_lightset *out){ (void)info; if (out) memset(out, 0, sizeof *out); return NRW_FALLBACK; }
NRW_WEAK int nrw_lights_apply(nrw_unit *u, const nrw_lightset *ls){ (void)u; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_static_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls){ (void)u; (void)info; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_static_meshes(nrw_unit *u, const nrw_mesh_batch *b, const nrw_lightset *ls){ (void)u; (void)b; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_skin_bones(const nrw_unit_info *info, unsigned batch, nrw_bones *out){ (void)info; (void)batch; if (out) memset(out, 0, sizeof *out); return NRW_FALLBACK; }
NRW_WEAK int nrw_skin_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls){ (void)u; (void)info; (void)ls; return NRW_FALLBACK; }
NRW_WEAK int nrw_walk_classify(uint32_t node, uint32_t object, nrw_unit_info *out){ (void)node; (void)object; if (out) memset(out, 0, sizeof *out); return NRW_FALLBACK; }
NRW_WEAK int nrw_walk_prepare(nrw_unit_info *info){ (void)info; return NRW_FALLBACK; }
NRW_WEAK int nrw_walk_atomic(uint32_t node, uint32_t object, uint32_t *result){ (void)node; (void)object; (void)result; return NRW_FALLBACK; }
NRW_WEAK void nrw_walk_frame(void){}
#endif
