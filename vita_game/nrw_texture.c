/* NRW WP1: material + texture (nrw.h). The material, sampler, raster and
 * texture-enable state of the RW mesh loops (0896BCC8 static / rw189.c, 089534A8
 * skinned / model_geometry_native.c) as edits of a unit's working state.
 *
 * What the guest path does per material (rw189.c materials_loop, the device
 * configuration SHO_NGU_NO_SHADOW + SHO_FIX_N1_DIRECT) and what stands for it:
 *   ngu_rw_material (089671D0)      LIGHT edits, unlit: LIGHTING on, LIGHT0..3 off
 *   08969D50 (unlit only)           nine guest stores        -> declared exits
 *   n1_sampler_fields + ngu_tex_sampler (089675C0)            -> TEX edits
 *   088DE724                        not called (see below)
 *   n1_raster_fields + ngu_tex_raster (08967398)              -> TEX edits
 *   0898255C / 08982578 (sceGuEnable/Disable(STATE+188)) when STATE+192 flips
 *                                   enable bit edit + STATE+192 -> declared exit
 * The raster helpers are n1_words.h's own (shared with rw189.c and ngu.c), so
 * the fields are the same bits by construction.
 *
 * 088DE724 ("raster LRU") is a debug check (REA): it looks the raster up in the
 * 0x300-entry table at 08D3E840 and returns when found; when not, it formats
 * "Unknown raster referenced" into a buffer in its own stack frame. It writes
 * no global and its result is not used: there is nothing to declare.
 *
 * Guest words the unit itself (or a package before it) has declared are read
 * through the unit's exit list (tx_word), so STATE+192 / STATE+4 / 08D8B4C0
 * flip within a unit exactly as the guest's stores would make them.
 *
 * GE words (integration, 2026-11-08): 089676A0's body (it still runs on the
 * device: prepare_ngu.py RW keeps the bodies, SHO_NGU_NO_SHADOW or not) writes
 * two words at the list cursor 08D8BA7C (LTE 0, TME textured) and advances it
 * by 8; 0894DBC8 (MatFX UV transform) writes TMAP + TMATRIX (14 words), 0894DCB0
 * one TMAP word. No interpreter reads these state words any more (no PRIM
 * reaches the list since ngu), but the cursor is read: sceGuGetMemory
 * (08982BC0) carves vertex memory at it (record vaddrs), vol303 builds the
 * flashlight volume there, flash293 puts its markers there. So the unit
 * declares the same words at the same place and the cursor's advance as exits:
 * live mode leaves the list and the cursor bit-identical to the guest, and the
 * compare harness checks them. Nothing here builds or parses a list: these
 * are the words the replaced bodies store. */
#include "nrw.h"
#include "n1_words.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>

#define TX_FLAGS   0x08CF8298u   /* rw189 FLAGS */
#define TX_STATE   0x08D8B3F8u   /* +4 last raster, +188 texture state index, +192 texture enabled */
#define TX_LIT     0x08D8B4C0u   /* N1_LIGHTING */
#define TX_AMBIENT 0x08D8D3F0u   /* the world ambient, RGBA floats */
#define TX_UV_Z    0x08CF8030u   /* MatFX UV transform: third column x, y, z */
#define TX_UV_W    0x08CF8034u   /* and w */
#define TX_ONE_255 0x3B808081u   /* 1/255 */

/* The two prototypes nrw.h lacks (MatFX UV transform, see the WP1 report). */
int nrw_uv_transform(nrw_unit *u, uint32_t matrix);
int nrw_uv_transform_end(nrw_unit *u);

/* ---- guest reads ------------------------------------------------------------ */
static unsigned tx_bad;   /* reads that found no mapped guest memory (R8: one unit at a time) */
static uint32_t tx_r32(uint32_t a){
    const void *p = psp_mem_read_ptr(a, 4); uint32_t v = 0;
    if (p) memcpy(&v, p, 4); else tx_bad++;
    return v;
}
/* A guest word as the unit's declared writes leave it (in order, a later write
 * over the same bytes wins). */
static uint32_t tx_word(const nrw_unit *u, uint32_t a){
    uint32_t v = tx_r32(a); uint8_t b[4]; memcpy(b, &v, 4);
    for (uint32_t i = 0; i < u->exit.nw && i < NRW_EXIT_WRITES; i++) {
        const nrw_exit_item *w = &u->exit.w[i];
        for (uint32_t k = 0; k < 4u; k++) {
            const uint32_t d = a + k - w->addr;
            if (d < w->bytes) b[k] = u->exit.data[w->off + d];
        }
    }
    memcpy(&v, b, 4);
    return v;
}
static void tx_floats(const nrw_unit *u, uint32_t a, float *f, unsigned n){
    for (unsigned k = 0; k < n; k++) { const uint32_t w = tx_word(u, a + 4u * k); memcpy(&f[k], &w, 4); }
}

/* ---- declared exits ------------------------------------------------------------ */
/* When the last declared item touching these bytes is exactly this range (and
 * class), it takes the new value in place: no item after it overlaps, so the
 * committed and compared result is the same and the list does not grow per mesh. */
static int tx_exit_in(nrw_exit *x, nrw_exit_item *items, uint32_t n, uint32_t addr, const void *src, uint32_t bytes, int cls){
    for (uint32_t i = n; i-- > 0;) {
        nrw_exit_item *w = &items[i];
        if (addr < w->addr + w->bytes && w->addr < addr + bytes) {
            if (w->addr != addr || w->bytes != bytes || w->cls != (uint32_t)cls) return 0;
            memcpy(x->data + w->off, src, bytes);
            return 1;
        }
    }
    return 0;
}
static int tx_exit_guest_n(nrw_unit *u, uint32_t addr, const uint32_t *v, uint32_t words){
    return tx_exit_in(&u->exit, u->exit.w, u->exit.nw, addr, v, 4u * words, NRW_C_EXACT) ||
           nrw_exit_guest(u, addr, v, 4u * words, NRW_C_EXACT);
}
static int tx_exit_guest(nrw_unit *u, uint32_t addr, uint32_t value){ return tx_exit_guest_n(u, addr, &value, 1); }
static int tx_exit_cpu(nrw_unit *u, uint32_t offset, const void *src, uint32_t bytes){
    return tx_exit_in(&u->exit, u->exit.c, u->exit.nc, offset, src, bytes, NRW_C_FLOAT) ||
           nrw_exit_cpu(u, offset, src, bytes, NRW_C_FLOAT);
}
/* Room for `items` more guest writes of `bytes` (checked before any edit, R2). */
static int tx_room(const nrw_unit *u, uint32_t items, uint32_t bytes){
    return !u->exit.overflow && u->exit.nw + items <= NRW_EXIT_WRITES && u->exit.used + bytes <= NRW_EXIT_BYTES;
}
/* The list cursor as the unit's declared writes leave it, and whether `words`
 * GE words fit there (word aligned, mapped): 0 = the body's stores could not be
 * reproduced (checked before any edit). */
static int tx_ge_at(const nrw_unit *u, uint32_t words, uint32_t *at){
    tx_bad = 0;
    const uint32_t a = tx_word(u, N1_CURSOR);
    *at = a;
    return !tx_bad && !(a & 3u) && psp_mem_read_ptr(a & PSP_ADDR_MASK, 4u * words) != NULL;
}
/* The body's stores: the words at the cursor, then the cursor past them. */
static int tx_ge_put(nrw_unit *u, uint32_t at, const uint32_t *w, uint32_t words){
    const uint32_t next = at + 4u * words;
    return nrw_exit_guest(u, at & PSP_ADDR_MASK, w, 4u * words, NRW_C_EXACT) && tx_exit_guest(u, N1_CURSOR, next);
}

/* ---- the texture enable ---------------------------------------------------------- */
/* 0898255C(x) / 08982578(x) = 089823C4(x, on): libgu's state switch. States
 * 0..19 except 2 (the scissor, ngu_scissor_enable) are ngu_set_enable(x, on)
 * through prepare_ngu.py's ENABLE table (NGU_* is libgu's order); 20 (patch
 * face) and 21 (texture doubling) are not enable bits. */
static int tx_state_ok(uint32_t s){ return s < 20u && s != 2u; }
static int tx_texture_enable(nrw_unit *u, uint32_t state, int on){
    nrw_set_enable(u, (int)state, on);
    return tx_exit_guest(u, TX_STATE + 192u, on ? 1u : 0u);
}
/* 08969D50: what the prelit material path stores. */
static const uint32_t tx_reset_addr[9] = { 0x08D856B4u, 0x08D856B8u, 0x08D856C0u, 0x08D856C4u,
                                           0x08D8B4C0u, 0x08D8B4C8u, 0x08D8B4D0u, 0x08D8B4D8u, 0x08D8B4E0u };
static const uint32_t tx_reset_value[9] = { 4, 0, 0, 0, 0, 0, 0, 0, 0 };

/* ---- nrw_material_read ------------------------------------------------------------- */
int nrw_material_read(uint32_t material, uint32_t mesh_flags, uint32_t rw_flags, nrw_material *out){
    memset(out, 0, sizeof *out);
    if ((rw_flags & 4u) || !material) return NRW_DONE;   /* rw189: mat = 0, nothing is bound */
    tx_bad = 0;
    out->addr = material;
    const uint8_t *p = psp_mem_read_ptr(material, 24);
    if (!p) { out->flags = NRW_MAT_UNSUPPORTED; return NRW_FALLBACK; }
    memcpy(&out->rgba, p + 4, 4); memcpy(&out->ambient, p + 12, 4); memcpy(&out->specular, p + 16, 4); memcpy(&out->diffuse, p + 20, 4);
    if (mesh_flags & 0x40u) out->flags |= NRW_MAT_TINT;
    const uint32_t texture = tx_r32(material);
    out->texture = texture;
    if (!tx_state_ok(tx_r32(TX_STATE + 188u))) out->flags |= NRW_MAT_UNSUPPORTED;
    if (texture && (mesh_flags & 0x84u)) {
        const uint32_t raster = tx_r32(texture);
        if (raster) {
            uint32_t alternate = 0;
            if (rw_flags & 2u) {
                /* the extension's alternate goes into raster+8 (the palette) for
                 * the sampler and raster calls. Without one rw189 still keeps the
                 * raster as `last` with an older material's sampler bits, and
                 * FLAGS 0x200 records into the batch cursor: the guest does both. */
                alternate = tx_r32(raster + tx_r32(N1_PLUGIN) + 100u);
                if (!alternate || (rw_flags & 0x200u)) out->flags |= NRW_MAT_UNSUPPORTED;
                out->flags |= NRW_MAT_ALTERNATE;
            }
            n1_sampler_state ss; n1_sampler_fields(tx_r32, texture, &ss);
            n1_raster_state rs = { 0 }; n1_raster_fields(tx_r32, raster, &rs);   /* clut_* set only with a CLUT (gcc -Wextra) */
            if (alternate && rs.clut_on) rs.clut_addr = alternate;
            out->wrap_u = ss.wrap_u; out->wrap_v = ss.wrap_v; out->filter = ss.filter; out->sampler_bits = ss.bits;
            out->levels = rs.levels; out->clut_on = rs.clut_on;
            for (unsigned l = 0; l < rs.levels && l < N1_LEVELS; l++) { out->size[l] = rs.size[l]; out->tbp[l] = rs.tbp[l]; }
            out->clut_addr = rs.clut_on ? rs.clut_addr : 0u; out->clut_blocks = rs.clut_on ? rs.clut_blocks : 0u;
            out->format = rs.format; out->swizzle = rs.swizzle;
            out->raster = raster; out->flags |= NRW_MAT_TEXTURED;
        }
    }
    if (tx_bad) out->flags |= NRW_MAT_UNSUPPORTED;
    return (out->flags & NRW_MAT_UNSUPPORTED) ? NRW_FALLBACK : NRW_DONE;
}

/* ---- nrw_material_bind ------------------------------------------------------------- */
static uint32_t tx_byte(float x){ x *= 255.0f; return x <= 0.0f ? 0u : x >= 255.0f ? 255u : (uint32_t)x; }   /* ngu_byte */
int nrw_material_bind(nrw_unit *u, const nrw_material *m, uint32_t mesh_flags, const nrw_lightset *ls){
    if (!u || !m || (m->flags & NRW_MAT_UNSUPPORTED)) return NRW_FALLBACK;
    if (!m->addr) return NRW_DONE;
    const int textured = (mesh_flags & 0x84u) && m->texture && (m->flags & NRW_MAT_TEXTURED);
    if (textured && (!m->levels || m->levels > N1_LEVELS)) return NRW_FALLBACK;
    /* every input first, then the edits (R2: no partial bind) */
    tx_bad = 0;
    const uint32_t lit = ls ? ls->lit : tx_word(u, TX_LIT);
    float wa[4] = { 0, 0, 0, 0 };
    if (lit) { if (ls) memcpy(wa, ls->world_ambient, sizeof wa); else tx_floats(u, TX_AMBIENT, wa, 4); }
    const uint32_t state = tx_word(u, TX_STATE + 188u), on = tx_word(u, TX_STATE + 192u);
    if (tx_bad || !tx_state_ok(state) || !tx_room(u, 10u, 40u)) return NRW_FALLBACK;

    /* ngu_rw_material (089671D0) */
    if (!lit) {
        NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.light_ambient, m->rgba);
        NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.emissive, 0u); NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.ambient, 0xFFFFFFFFu);
        nrw_set_enable(u, NGU_LIGHTING, 1);
        for (int l = 0; l < 4; l++) nrw_set_enable(u, NGU_LIGHT0 + l, 0);
        for (unsigned i = 0; i < 9; i++) if (!tx_exit_guest(u, tx_reset_addr[i], tx_reset_value[i])) return NRW_FALLBACK;   /* 08969D50 */
    } else {
        const float amb = m->ambient, dif = m->diffuse;
        float em[4], df[4] = { dif, dif, dif, 1.0f };
        for (int k = 0; k < 4; k++) em[k] = (k < 3 ? amb : 1.0f) * wa[k];
        if (mesh_flags & 0x40u) for (int k = 0; k < 4; k++) { const float c = (float)(m->rgba >> (8 * k) & 0xFFu) / 255.0f; em[k] *= c; df[k] *= c; }
        NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.emissive, tx_byte(em[0]) | tx_byte(em[1]) << 8 | tx_byte(em[2]) << 16);
        NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.diffuse, tx_byte(df[0]) | tx_byte(df[1]) << 8 | tx_byte(df[2]) << 16);
        NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.light_ambient, (u->s.l.light_ambient & 0xFFFFFFu) | tx_byte(em[3]) << 24);
    }
    /* sampler, raster, texture enable (rw189 materials_loop) */
    if (textured) {
        /* ngu_tex_sampler */
        NRW_PUT(u, NGU_BLK_TEX, u->s.t.wrap_u, (int)(m->wrap_u & 1u)); NRW_PUT(u, NGU_BLK_TEX, u->s.t.wrap_v, (int)(m->wrap_v & 1u));
        if (!(m->filter >> 24)) {   /* m=0: no filter word */
            NRW_PUT(u, NGU_BLK_TEX, u->s.t.min_filter, (int)(m->filter & 7u)); NRW_PUT(u, NGU_BLK_TEX, u->s.t.mag_filter, (int)(m->filter >> 8 & 7u));
        }
        /* ngu_tex_raster: a level of zero width or height keeps its log2 sizes */
        const unsigned n = m->levels;
        for (unsigned l = 0; l < n; l++) {
            const uint32_t size = m->size[l], sw = size & 0x3FFu, sh = size >> 10 & 0x3FFu;
            NRW_PUT(u, NGU_BLK_TEX, u->s.t.addr[l], m->tbp[l] & 0x0FFFFFFFu); NRW_PUT(u, NGU_BLK_TEX, u->s.t.bw[l], size >> 20 & 0x3FFu);
            if (sw && sh) { NRW_PUT(u, NGU_BLK_TEX, u->s.t.w[l], 31 - __builtin_clz(sw)); NRW_PUT(u, NGU_BLK_TEX, u->s.t.h[l], 31 - __builtin_clz(sh)); }
        }
        if (m->clut_on) { NRW_PUT(u, NGU_BLK_TEX, u->s.t.clut_addr, m->clut_addr & 0x0FFFFFFFu); NRW_PUT(u, NGU_BLK_TEX, u->s.t.clut_blocks, (int)m->clut_blocks); }
        NRW_PUT(u, NGU_BLK_TEX, u->s.t.swizzle, (int)(m->swizzle & 1u)); NRW_PUT(u, NGU_BLK_TEX, u->s.t.clut_multi, 0);
        NRW_PUT(u, NGU_BLK_TEX, u->s.t.levels, (int)(n - 1u));
        NRW_PUT(u, NGU_BLK_TEX, u->s.t.format, (int)(m->format & 0xFu));
        if (!on && !tx_texture_enable(u, state, 1)) return NRW_FALLBACK;
    } else if (on && !tx_texture_enable(u, state, 0)) return NRW_FALLBACK;
    return NRW_DONE;
}

/* ---- mesh start and end ----------------------------------------------------------- */
int nrw_mesh_begin(nrw_unit *u, uint32_t mesh_flags, const nrw_lightset *ls){
    if (!u) return NRW_FALLBACK;
    tx_bad = 0;
    const uint32_t rw = tx_word(u, TX_FLAGS);
    float wa[4];
    if (ls) memcpy(wa, ls->world_ambient, sizeof wa); else tx_floats(u, TX_AMBIENT, wa, 4);
    if (tx_bad) return NRW_FALLBACK;
    if (rw & 4u) return NRW_DONE;   /* ngu_rw_mesh_header and the VFPU set-up both skip */
    if (u->exit.overflow || u->exit.nc + 2u > NRW_EXIT_CPU || u->exit.used + 24u > NRW_EXIT_BYTES) return NRW_FALLBACK;
    /* ngu_rw_mesh_header: material(1, 0), ambient(0xFFFFFF, 1), material(3, 0), color_material */
    NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.ambient, u->s.l.ambient & 0xFF000000u);
    NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.light_ambient, (u->s.l.light_ambient & 0xFF000000u) | 0xFFFFFFu);
    NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.specular, 0u);
    NRW_PUT(u, NGU_BLK_LIGHT, u->s.l.update, ((mesh_flags & 0xFu) >> 3) & 7u);
    /* the vertex-colour VFPU state its callees read: lv.q C000 <- 08D8D3F0
     * (v[0..3]), vimm S032 <- 255 (v[98]), mtv S033 <- 1/255 (v[99]). The
     * static entry also leaves 1/255 in $at, a dead assembler temporary that
     * the skinned one does not set: not declared. */
    const uint32_t lanes[2] = { 0x437F0000u /* 255.0f */, TX_ONE_255 };
    if (!tx_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[0]), wa, sizeof wa)) return NRW_FALLBACK;
    if (!tx_exit_cpu(u, (uint32_t)offsetof(psp_cpu_state, v[98]), lanes, sizeof lanes)) return NRW_FALLBACK;
    return NRW_DONE;
}
int nrw_mesh_end(nrw_unit *u, const nrw_material *last, uint32_t mesh_flags, const nrw_lightset *ls){
    (void)mesh_flags; (void)ls;
    if (!u) return NRW_FALLBACK;
    tx_bad = 0;
    const uint32_t rw = tx_word(u, TX_FLAGS), textured = tx_word(u, TX_STATE + 4u) != 0;
    if (tx_bad || !tx_room(u, 7u, 68u)) return NRW_FALLBACK;
    uint32_t at = 0;
    if (!(rw & 4u) && !tx_ge_at(u, 2u, &at)) return NRW_FALLBACK;
    if (!(rw & 4u)) {   /* 089676A0: ngu_rw_mesh_end + its body (two GE words, the cursor, two stores) */
        const uint32_t ge[2] = { 0x17000000u, 0x1E000000u | textured };   /* LTE 0, TME */
        nrw_set_enable(u, NGU_LIGHTING, 0);
        nrw_set_enable(u, NGU_TEXTURE_2D, (int)textured);
        if (!tx_ge_put(u, at, ge, 2u)) return NRW_FALLBACK;
        if (!tx_exit_guest(u, TX_STATE + 192u, textured) || !tx_exit_guest(u, TX_LIT, 0u)) return NRW_FALLBACK;
    }
    if (last && last->raster) {   /* rw189 after the loop: the last raster and its sampler bits */
        const uint32_t b = last->sampler_bits;
        const uint32_t w0[4] = { last->raster, 0u, b & 7u, b >> 3 & 7u }, w1 = b >> 6 & 7u;
        const uint32_t w2[4] = { b >> 9 & 7u, b >> 12 & 7u, b >> 15 & 7u, b >> 18 & 1u };
        if (!tx_exit_guest_n(u, TX_STATE + 4u, w0, 4) || !tx_exit_guest(u, TX_STATE + 36u, w1) ||
            !tx_exit_guest_n(u, TX_STATE + 304u, w2, 4)) return NRW_FALLBACK;
    }
    return NRW_DONE;
}

/* ---- MatFX UV transform (0894DBC8 / 0894DCB0 as ngu_rw_uv_transform/_end) ---------- */
int nrw_uv_transform(nrw_unit *u, uint32_t matrix){
    if (!u) return NRW_FALLBACK;
    const uint8_t *p = psp_mem_read_ptr(matrix, 56), *q = psp_mem_read_ptr(TX_UV_Z, 8);
    if (!p || !q) return NRW_FALLBACK;
    float z, w; memcpy(&z, q, 4); memcpy(&w, q + 4, 4);
    uint32_t mw[14], zw, ww; memcpy(mw, p, sizeof mw); memcpy(&zw, q, 4); memcpy(&ww, q + 4, 4);
    uint32_t at;
    if (!tx_room(u, 2u, 60u + 4u) || !tx_ge_at(u, 14u, &at)) return NRW_FALLBACK;
    /* 0894DBC8's words: TMAP (UV matrix, projection 1), TMATRIX start, the 12
     * matrix words (x, y of each row from the matrix, z = 08CF8030, the last w = 08CF8034) */
    const uint32_t D = 0x41000000u, ge[14] = {
        0xC0000101u, 0x40000000u, D | mw[0] >> 8, D | mw[1] >> 8, D | zw >> 8, D | mw[4] >> 8, D | mw[5] >> 8, D | zw >> 8,
        D | mw[8] >> 8, D | mw[9] >> 8, D | zw >> 8, D | mw[12] >> 8, D | mw[13] >> 8, D | ww >> 8 };
    ngu_m43 t;
    for (int r = 0; r < 4; r++) {
        memcpy(&t.r[r][0], p + 16 * r, 4); memcpy(&t.r[r][1], p + 16 * r + 4, 4);
        t.r[r][2] = r < 3 ? z : w;
    }
    NRW_PUT(u, NGU_BLK_TEX, u->s.t.map_mode, 1); NRW_PUT(u, NGU_BLK_TEX, u->s.t.proj_mode, 1);
    NRW_PUTN(u, NGU_BLK_VIEW, &u->s.v.texmtx, &t, sizeof t);
    return tx_ge_put(u, at, ge, 14u) ? NRW_DONE : NRW_FALLBACK;
}
int nrw_uv_transform_end(nrw_unit *u){
    if (!u) return NRW_FALLBACK;
    uint32_t at;
    if (!tx_room(u, 2u, 8u) || !tx_ge_at(u, 1u, &at)) return NRW_FALLBACK;
    const uint32_t ge = 0xC0000100u;   /* 0894DCB0: TMAP (UV, projection 1) */
    NRW_PUT(u, NGU_BLK_TEX, u->s.t.map_mode, 0); NRW_PUT(u, NGU_BLK_TEX, u->s.t.proj_mode, 1);
    return tx_ge_put(u, at, &ge, 1u) ? NRW_DONE : NRW_FALLBACK;
}
