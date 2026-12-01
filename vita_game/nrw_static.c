/* NRW WP2: a static atomic's T[8] (0896B728, static_model_native.c) and its
 * mesh batch loop (0896BCC8, rw189.c sho_rw189_static_batches) as native
 * C on a unit (nrw.h). Material and texture binding are WP1's
 * (nrw_material_read / nrw_material_bind / nrw_mesh_begin / nrw_mesh_end).
 *
 * What runs here, in the original's order:
 *   classification   high nibble of the geometry plugin word (08D8D450): bit
 *                    4 tests the atomic's sphere through the frame LTM against
 *                    the camera's six planes (0896ADC4 + 089962C8): clip mode
 *                    2 when it reaches out, | 4 for bit 8
 *   model matrix     unless the resEntry matrix carries 0x20000: push
 *                    (0898A1E8), the matrix with its fourth column 0,0,0,1
 *                    (vidt) times the top (0898A92C), dirty bit of the stack
 *   0898A534         the world top camera-relative into XFORM.world
 *                    (0898A3F4 = ngu_native_matrix43), dirty word 0
 *   0898A7E4+0896F998 the clip matrix (world, origin removed, times view) to
 *                    08D85850 and its flag 08CF8574
 *   0897E100         nothing to flush (dirty word 0)
 *   mesh loop        WP1 begin, per mesh WP1 bind + one draw (whole meshes;
 *                    clip modes draw a 0x1FF list/strip whole as N2 does),
 *                    WP1 end
 *   pop              0898A8EC
 * Declared exits (guest): the matrix stack slot, the product at top+64 and
 * the dirty word (in their store order), the clip matrix and its flag,
 * 08CF82B8 (the last clipped mesh's +8). psp_cpu: M000 (the model matrix as
 * load_model_transform leaves it), M500/M600/M700 (view, world, clip of the
 * last vmmul), and after a clipped mesh v0..v3 (the world ambient), v98
 * (255) and v99 (1/255) as rw189 reloads them. Not declared, dead by the
 * ABI as in the reference: the 208-byte scratch frame below sp, GPR
 * temporaries.
 *
 * Fallbacks, all before the first emit (R2): sectors (clip mode 1), a dirty
 * frame hierarchy, an unaligned stack top or model matrix, view/projection/
 * texture matrix dirty (0898A99C keeps GE words), 0898A534's debug record
 * (08CF82C0), pending VFPU prefixes, a render-state flush pending (0897E100
 * dirty word), the pass flags 0x20/0x40/0x80/0x100/0x200 (deferred list,
 * batch cursor, replay, record-only, texture owner), a batch cursor at
 * 08CF82BC, prebuilt GE material lists (resource+32 nonzero), more than 64
 * meshes, a mesh draw ngu_emit_check refuses or that has a primitive > 7 or
 * a count 0 / > 65535, a clipped mesh that is not a 0x1FF list or strip (or
 * N2 off: CPU clip 08971324), a material WP1 cannot read, WP1 refusing the
 * mesh begin. */
#include "nrw.h"
#include "render_matrix.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stddef.h>

extern int sho_n2_on;   /* rw189.c: N2, whole 0x1FF meshes in clip modes */

#define NS_RW 0x08CF8634u
#define NS_FLAGS 0x08CF8298u
#define NS_CURSOR 0x08CF82BCu
#define NS_OWNER 0x08CF82C0u
#define NS_CLIP_REF 0x08CF82B8u
#define NS_PLUGIN 0x08D8D450u
#define NS_PLANES_OFF 0x08D8D478u
#define NS_MS_INDEX 0x08D8D494u
#define NS_MS_TOP 0x08D8D498u
#define NS_MS_DIRTY 0x08D8D4A8u
#define NS_ORIGIN 0x08D8B580u
#define NS_GS 0x08D8B3F8u
#define NS_AMBIENT 0x08D8D3F0u
#define NS_CLIP 0x08D85850u
#define NS_CLIP_DIRTY 0x08CF8574u
#define NS_MESHES 64u

/* ---- reads: guest bytes overlaid by the unit's declared writes ------------ */
static int ns_read(const nrw_unit *u, uint32_t addr, void *dst, uint32_t n){
    const void *p = psp_mem_read_ptr(addr, n);
    if (p) memcpy(dst, p, n); else memset(dst, 0, n);
    if (u) for (uint32_t i = 0; i < u->exit.nw; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        const uint64_t lo = addr > w->addr ? addr : w->addr;
        const uint64_t hi = (uint64_t)addr + n < (uint64_t)w->addr + w->bytes ? (uint64_t)addr + n : (uint64_t)w->addr + w->bytes;
        for (uint64_t a = lo; a < hi; a++) ((uint8_t *)dst)[a - addr] = u->exit.data[w->off + (a - w->addr)];
    }
    return p != NULL;
}
static uint32_t ns_word(const nrw_unit *u, uint32_t a){ uint32_t v; ns_read(u, a, &v, 4); return v; }
static uint32_t ns_half(const nrw_unit *u, uint32_t a){ uint16_t v; ns_read(u, a, &v, 2); return v; }
static uint32_t ns_bits(float f){ uint32_t b; memcpy(&b, &f, 4); return b; }
/* a VFPU matrix bank as lv.q of rows 0..3 into columns leaves it */
static int ns_exit_bank(nrw_unit *u, unsigned bank, const float m[16]){
    int ok = 1;
    for (unsigned c = 0; c < 4; c++) ok &= nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[0]) + 4u * (bank * 4u + c * 32u), m + 4u * c, 16, NRW_C_FLOAT);
    return ok;
}
/* the runtime's vmmul as these leaves use it (vd M7, vs E5 transposed, vt
 * M6): out row c = right row c times left, i.e. out = right x left */
static void ns_product(float out[16], const float right[16], const float left[16]){
    float d[16];
    for (unsigned c = 0; c < 4; c++) for (unsigned r = 0; r < 4; r++)
        d[c * 4 + r] = ((right[c * 4] * left[r] + right[c * 4 + 1] * left[4 + r]) + right[c * 4 + 2] * left[8 + r]) + right[c * 4 + 3] * left[12 + r];
    memcpy(out, d, sizeof d);
}

/* ---- the mesh batch loop ---------------------------------------------------- */
typedef struct {
    uint32_t m, mat;
    int has_mat, clip;
    nrw_material mt;
    nrw_draw d;
} ns_mesh;
typedef struct {
    nrw_mesh_batch b;
    uint32_t rw_flags, n, last_clip;
    ns_mesh mesh[NS_MESHES];
} ns_batch;
static ns_batch ns_one;   /* R8: one unit at a time */

static int ns_batch_prepare(const nrw_unit *u, const nrw_mesh_batch *b, ns_batch *p){
    memset(&p->b, 0, sizeof p->b);
    p->b = *b; p->n = 0; p->last_clip = 0xFFFFFFFFu;
    if (b->count > NS_MESHES || (b->clip_mode & 1u)) return 0;
    p->rw_flags = ns_word(u, NS_FLAGS);
    if (p->rw_flags & 0x3E0u) return 0;
    if (ns_word(u, b->base)) return 0;             /* prebuilt GE material lists */
    if (ns_word(u, NS_CURSOR)) return 0;           /* record() would write the batch cursor */
    const psp_cpu_state *cpu = &psp_cpu;
    if (b->clip_mode && (cpu->vfpu_ctrl[PSP_VFPU_PFXS] != 0xE4u || cpu->vfpu_ctrl[PSP_VFPU_PFXT] != 0xE4u || cpu->vfpu_ctrl[PSP_VFPU_PFXD])) return 0;
    for (uint32_t i = 0; i < b->count; i++) {
        ns_mesh *e = &p->mesh[i];
        memset(e, 0, sizeof *e);
        const uint32_t m = b->base + i * 32u;
        uint32_t w[8]; ns_read(u, m, w, sizeof w);
        e->m = m;
        e->mat = (p->rw_flags & 4u) ? 0u : w[1];
        if (e->mat) {
            if (nrw_material_read(e->mat, b->flags, p->rw_flags, &e->mt) != NRW_DONE || (e->mt.flags & NRW_MAT_UNSUPPORTED)) return 0;
            e->has_mat = 1;
        }
        const uint32_t prim = w[3], vtype = w[4], count = w[5];
        if (prim > 7u || !count || count > 0xFFFFu) return 0;
        nrw_draw *d = &e->d;
        d->prim = (uint8_t)prim; d->vsrc = d->isrc = NRW_SRC_GUEST; d->count = (uint16_t)count;
        d->vtype = vtype; d->iaddr = w[6]; d->vaddr = w[7];
        d->mesh = m; d->material = e->mat; d->raster = e->has_mat ? e->mt.raster : 0u;
        if (!ngu_emit_check(d, NULL, NULL, NULL)) return 0;
        if (b->clip_mode) {   /* clip(m, 0): N2 draws 0x1FF lists and strips whole */
            if (!(sho_n2_on && vtype == 0x1FFu && (prim == 3u || prim == 4u))) return 0;
            e->clip = 1; p->last_clip = i;
        }
    }
    p->n = b->count;
    return 1;
}
static int ns_batch_run(nrw_unit *u, ns_batch *p, const nrw_lightset *ls){
    const uint32_t flags = p->b.flags;
    if (nrw_mesh_begin(u, flags, ls) != NRW_DONE) return u->emitted ? (u->failed++, NRW_DONE) : NRW_FALLBACK;
    const nrw_material *last = NULL;
    for (uint32_t i = 0; i < p->n; i++) {
        ns_mesh *e = &p->mesh[i];
        if (e->has_mat) {
            if (nrw_material_bind(u, &e->mt, flags, ls) != NRW_DONE) {
                if (!u->emitted) return NRW_FALLBACK;
                u->failed++; return NRW_DONE;   /* R2: a unit that emitted completes */
            }
            if (e->mt.raster) last = &e->mt;   /* the last material bound with a raster */
        }
        (void)nrw_emit(u, &e->d);
        if (e->clip && i == p->last_clip) {
            /* the last clipped mesh: 08CF82B8 and rw189's VFPU reload */
            const uint32_t ref = ns_word(u, e->m + 8u);
            float amb[4]; ns_read(u, NS_AMBIENT, amb, 16);
            const uint32_t tail[2] = { ns_bits(255.0f), 0x3B808081u };
            int ok = nrw_exit_guest(u, NS_CLIP_REF, &ref, 4, NRW_C_EXACT);
            ok &= nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[0]), amb, 16, NRW_C_FLOAT);
            ok &= nrw_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[98]), tail, 8, NRW_C_EXACT);
            if (!ok) u->failed++;
        }
    }
    if (nrw_mesh_end(u, last, flags, ls) != NRW_DONE) u->failed++;
    return NRW_DONE;
}
int nrw_static_meshes(nrw_unit *u, const nrw_mesh_batch *b, const nrw_lightset *ls){
    if (!u || !b || u->exit.overflow) return NRW_FALLBACK;
    if (!ns_batch_prepare(u, b, &ns_one)) return NRW_FALLBACK;
    return ns_batch_run(u, &ns_one, ls);
}

/* ---- 0896ADC4: the atomic's sphere through its LTM against the camera ----- */
static uint32_t ns_classify(const nrw_unit *u, uint32_t camera, const float sphere[4], const float m[16]){
    float c[3];
    for (unsigned i = 0; i < 3; i++) c[i] = ((sphere[0] * m[i] + sphere[1] * m[4 + i]) + sphere[2] * m[8 + i]) + m[12 + i];   /* 089962C8 */
    float r = sphere[3];
    if ((ns_bits(m[3]) & 3u) != 3u) {
        const float up = m[4] * m[4] + m[5] * m[5] + m[6] * m[6], at = m[8] * m[8] + m[9] * m[9] + m[10] * m[10];
        float right = m[0] * m[0] + m[1] * m[1] + m[2] * m[2], most = at;
        if (at <= up) most = up;
        if (right < most) { right = at; if (at <= up) right = up; }
        r = r * sqrtf(right);
    }
    const uint32_t planes = camera + ns_word(u, NS_PLANES_OFF) + 0x60u;
    for (unsigned k = 0; k < 6; k++) {
        float q[4]; ns_read(u, planes + 20u * k, q, 16);
        if (-r < ((c[0] * q[0] + c[1] * q[1]) + c[2] * q[2]) - q[3]) return 1;
    }
    return 2;
}

/* ---- T[8] 0896B728 ---------------------------------------------------------- */
int nrw_static_render(nrw_unit *u, const nrw_unit_info *info, const nrw_lightset *ls){
    if (!u || !info || u->exit.overflow || (info->kind & ~(uint32_t)(NRW_K_STATIC | NRW_K_LIGHTS))) return NRW_FALLBACK;
    const uint32_t resource = info->res_entry, atomic = info->atomic, flags = info->geometry_flags;
    if (!resource || !atomic) return NRW_FALLBACK;
    const psp_cpu_state *cpu = &psp_cpu;
    if (cpu->vfpu_ctrl[PSP_VFPU_PFXS] != 0xE4u || cpu->vfpu_ctrl[PSP_VFPU_PFXT] != 0xE4u || cpu->vfpu_ctrl[PSP_VFPU_PFXD]) return NRW_FALLBACK;
    /* classification (object type 1) */
    uint32_t clip_mode = 0, camera = 0;
    const uint32_t high = ns_word(u, ns_word(u, atomic + 24u) + ns_word(u, NS_PLUGIN)) >> 28;
    if (high & 4u) {
        camera = ns_word(u, ns_word(u, NS_RW));
        const uint32_t frame = ns_word(u, atomic + 4u);
        uint8_t root[4]; ns_read(u, ns_word(u, frame + 160u) + 0u, root, 4);
        if (root[3] & 1u) return NRW_FALLBACK;   /* 08976CA0 would sync */
        float m[16], s[4]; ns_read(u, frame + 0x50u, m, 64); ns_read(u, atomic + 28u, s, 16);
        if (ns_classify(u, camera, s, m) == 1u) clip_mode = 2;
        if (high & 8u) clip_mode |= 4u;
    }
    const uint32_t count0 = ns_half(u, resource + 30u), base = resource + 32u;
    const uint32_t tail = base + count0 * 32u, table = tail + 16u;
    const uint32_t model = ns_word(u, table + 56u);
    const int already = (ns_word(u, model + 12u) & 0x20000u) != 0;
    const uint32_t index = ns_word(u, NS_MS_INDEX);
    if (index > 3u) return NRW_FALLBACK;
    const uint32_t slot = NS_MS_TOP + 4u * index, top = ns_word(u, slot);
    uint32_t dirty = ns_word(u, NS_MS_DIRTY);
    float mm[16], old[16], prod[16];
    if (!already) {
        if ((top & 15u) || (model & 15u)) return NRW_FALLBACK;
        ns_read(u, model, mm, 64);
        mm[3] = mm[7] = mm[11] = 0.0f; mm[15] = 1.0f;     /* vidt R003 */
        ns_read(u, top, old, 64);
        ns_product(prod, mm, old);                         /* 0898A92C: model x top */
        dirty |= 1u << (index & 31u);
    }
    /* 0898A534 */
    if (dirty & 0xBu) return NRW_FALLBACK;
    const uint32_t top2 = (!already && index == 2u) ? top + 64u : ns_word(u, NS_MS_TOP + 8u);
    float world[16] = { 0 }, origin[3];
    if (dirty & 4u) {
        if (ns_word(u, NS_OWNER)) return NRW_FALLBACK;    /* the debug record */
        if (!already && index == 2u) memcpy(world, prod, 60); else ns_read(u, top2, world, 60);
    }
    ns_read(u, NS_ORIGIN, origin, 12);
    /* 0898A7E4: world top (origin removed) x view top */
    const uint32_t vtop = (!already && index == 1u) ? top + 64u : ns_word(u, NS_MS_TOP + 4u);
    float view[16], wrel[16], clip[16];
    if (!already && index == 1u) memcpy(view, prod, 64); else ns_read(u, vtop & ~15u, view, 64);
    if (!already && index == 2u) memcpy(wrel, prod, 64); else ns_read(u, top2, wrel, 64);
    for (unsigned i = 0; i < 3; i++) wrel[12 + i] = wrel[12 + i] - origin[i];
    ns_product(clip, wrel, view);
    /* 0897E100 */
    if (ns_word(u, NS_GS)) return NRW_FALLBACK;
    /* the mesh loop, decided before anything is declared */
    const nrw_mesh_batch b = { base, ns_half(u, resource + 30u), clip_mode, camera, flags, tail, table, { 0 } };
    if (!ns_batch_prepare(u, &b, &ns_one)) return NRW_FALLBACK;
    /* effects */
    int ok = 1;
    if (!already) {
        const uint32_t pushed = top + 64u, d1 = ns_word(u, NS_MS_DIRTY) | 1u << (index & 31u);
        ok &= nrw_exit_guest(u, slot, &pushed, 4, NRW_C_EXACT);
        ok &= nrw_exit_guest(u, top + 64u, prod, 64, NRW_C_FLOAT);
        ok &= nrw_exit_guest(u, NS_MS_DIRTY, &d1, 4, NRW_C_EXACT);
        ok &= ns_exit_bank(u, 0, mm);
    }
    const uint32_t zero = 0, one = 1;
    ok &= nrw_exit_guest(u, NS_MS_DIRTY, &zero, 4, NRW_C_EXACT);
    ok &= nrw_exit_guest(u, NS_CLIP, clip, 64, NRW_C_FLOAT);
    ok &= nrw_exit_guest(u, NS_CLIP_DIRTY, &one, 4, NRW_C_EXACT);
    ok &= ns_exit_bank(u, 5, view);
    ok &= ns_exit_bank(u, 6, wrel);
    ok &= ns_exit_bank(u, 7, clip);
    if (!ok) return NRW_FALLBACK;
    if (dirty & 4u) {
        float src[16] = { 0 }, w43[12];
        memcpy(src, world, 60);
        sho_render_matrix_affine(w43, src, origin);
        NRW_PUTN(u, NGU_BLK_XFORM, &u->s.x.world, w43, sizeof w43);
    }
    const int rc = ns_batch_run(u, &ns_one, ls);
    if (rc != NRW_DONE) return rc;
    if (!already) {   /* 0898A8EC */
        const uint32_t d2 = 1u << (index & 31u);
        ok = nrw_exit_guest(u, slot, &top, 4, NRW_C_EXACT);
        ok &= nrw_exit_guest(u, NS_MS_DIRTY, &d2, 4, NRW_C_EXACT);
        if (!ok) u->failed++;
    }
    return NRW_DONE;
}