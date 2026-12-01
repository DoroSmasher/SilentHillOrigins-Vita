/* NRW WP0: the switch file, the per-unit compare harness, the comparator and
 * its reports (nrw.h).
 *
 * ux0:data/sho_native/nrw.txt, read once at the first nrw_mode(): "0" or no
 * file: off (no hook, no counters, nothing else runs); "1" live; "2" compare
 * (native into the side stream, the guest is shown); "3" live with every 32nd
 * frame compared. An optional second number is the feature mask (static 1,
 * lights 2, skinned 4, sectors 8, matfx 16), e.g. "2 0x5".
 *
 * A compared unit (see nrw.h nrw_cmp_open): the guest write serial, psp_cpu
 * and ngu's state, list position and stats are taken before the native pass
 * and must be unchanged after it (else NRW CMP MUTATION and the kind is off
 * for the session). After the guest subtree: its records against the side
 * stream's (header exact, blocks by the field tables below, vertices by
 * version or a memoised byte compare, indices exact, textures by descriptor
 * and version: a native peek that found an older version or none, where the
 * guest decoded a new one, is counted tex_new, not a mismatch), then ngu's
 * exit blocks against the unit's working state, the touch marks, and every
 * declared guest/cpu exit against what the guest left. The first mismatch per
 * (kind, field) prints one NRW CMP MISMATCH line (at most 256 lines), up to 8
 * units go to binary dumps, the resource is blacklisted for the session.
 * PERF NRW_CMP and PERF NRW_OLD every 10 s (frames published), counters
 * cumulative except the old-entry hits, which are per report. */
#include "nrw.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef NRW_CONFIG_PATH
#define NRW_CONFIG_PATH "ux0:data/sho_native/nrw.txt"
#endif
#define NRW_REPORT_US 10000000ull
#define NRW_LINES_MAX 256u
#define NRW_DUMPS_MAX 8u
uint64_t sho_pool_us(void);
extern uint64_t ngu_stats[12];

/* ---- switch ----------------------------------------------------------------- */
int nrw_mode_v = -1;
static uint32_t nrw_mask = NRW_K_ALL;
static uint64_t nrw_frames, nrw_report_at;
static nrw_cmp_stats nrw_st;
uint32_t nrw_old_hits[NRW_OLD_N];
void nrw_config_set(int mode, uint32_t mask){
    nrw_mode_v = mode >= NRW_MODE_OFF && mode <= NRW_MODE_LIVE_COMPARE ? mode : NRW_MODE_OFF;
    nrw_mask = mask & NRW_K_ALL;
    ngu_frame_hook = nrw_mode_v ? nrw_frame : NULL;
    if (nrw_mode_v) fprintf(stderr, "NRW mode=%d mask=%02X abi=%u\n", nrw_mode_v, (unsigned)nrw_mask, NRW_ABI);
}
int nrw_config_load(void){
    int mode = NRW_MODE_OFF; uint32_t mask = NRW_K_ALL;
    FILE *f = fopen(NRW_CONFIG_PATH, "r");
    if (f) {
        char line[64];
        if (fgets(line, sizeof line, f)) {
            char *end = line; const long m = strtol(line, &end, 10);
            if (end != line && m >= NRW_MODE_OFF && m <= NRW_MODE_LIVE_COMPARE) {
                mode = (int)m;
                char *e2 = end; const unsigned long k = strtoul(end, &e2, 0);
                if (e2 != end) mask = (uint32_t)k & NRW_K_ALL;
            }
        }
        fclose(f);
    }
    nrw_config_set(mode, mask);
    return nrw_mode_v;
}
uint32_t nrw_features(void){ return nrw_mode() ? nrw_mask : 0u; }

/* ---- blacklist ----------------------------------------------------------- */
#define NRW_BLACKLIST 1024u
static uint32_t nrw_black[NRW_BLACKLIST];
int nrw_blacklisted(uint32_t resource){
    if (!resource || !nrw_st.blacklisted) return 0;
    for (uint32_t k = 0, i = (resource * 2654435761u) >> 22; k < NRW_BLACKLIST; k++, i = (i + 1u) & (NRW_BLACKLIST - 1u)) {
        if (nrw_black[i] == resource) return 1;
        if (!nrw_black[i]) return 0;
    }
    return 0;
}
void nrw_blacklist_add(uint32_t resource){
    if (!resource || nrw_blacklisted(resource) || nrw_st.blacklisted >= NRW_BLACKLIST * 3u / 4u) return;
    for (uint32_t i = (resource * 2654435761u) >> 22; ; i = (i + 1u) & (NRW_BLACKLIST - 1u))
        if (!nrw_black[i]) { nrw_black[i] = resource; nrw_st.blacklisted++; return; }
}
/* Stable within a frame (R4): the frame count moves only at publication, and
 * what changes the answer (a mutation, a blacklisted resource) happens only in
 * compare frames, where every unit is shown by the guest anyway. */
int nrw_plan(uint32_t kind, uint32_t resource){
    const int m = nrw_mode();
    if (!m || !kind || (kind & nrw_mask) != kind || nrw_blacklisted(resource)) return NRW_PLAN_GUEST;
    if (m == NRW_MODE_LIVE) return NRW_PLAN_LIVE;
    if (m == NRW_MODE_COMPARE) return NRW_PLAN_COMPARE;
    return nrw_frames % 32u == 0u ? NRW_PLAN_COMPARE : NRW_PLAN_LIVE;
}

/* ---- field tables ---------------------------------------------------------- */
#define NRW_F(blk, name, cls) { #name, (uint16_t)offsetof(nrw_state, name), (uint16_t)sizeof(((nrw_state *)0)->name), (uint8_t)(blk), (uint8_t)(cls) }
#define NRW_LAMP(i) \
    NRW_F(NGU_BLK_LIGHT, l.light[i].type, NRW_C_EXACT), NRW_F(NGU_BLK_LIGHT, l.light[i].comps, NRW_C_EXACT), \
    NRW_F(NGU_BLK_LIGHT, l.light[i].pos, NRW_C_FLOAT), NRW_F(NGU_BLK_LIGHT, l.light[i].dir, NRW_C_FLOAT), \
    NRW_F(NGU_BLK_LIGHT, l.light[i].atten, NRW_C_FLOAT), NRW_F(NGU_BLK_LIGHT, l.light[i].spot_exp, NRW_C_FLOAT), \
    NRW_F(NGU_BLK_LIGHT, l.light[i].spot_cutoff, NRW_C_FLOAT), NRW_F(NGU_BLK_LIGHT, l.light[i].ambient, NRW_C_COLOUR8), \
    NRW_F(NGU_BLK_LIGHT, l.light[i].diffuse, NRW_C_COLOUR8), NRW_F(NGU_BLK_LIGHT, l.light[i].specular, NRW_C_COLOUR8)
static const nrw_field nrw_field_table[] = {
    NRW_F(NGU_BLK_XFORM, x.world, NRW_C_FLOAT), NRW_F(NGU_BLK_XFORM, x.bone, NRW_C_FLOAT), NRW_F(NGU_BLK_XFORM, x.vtype_bones, NRW_C_EXACT),
    NRW_F(NGU_BLK_VIEW, v.view, NRW_C_FLOAT), NRW_F(NGU_BLK_VIEW, v.proj, NRW_C_FLOAT), NRW_F(NGU_BLK_VIEW, v.texmtx, NRW_C_FLOAT),
    NRW_F(NGU_BLK_VIEW, v.vp_scale, NRW_C_FLOAT), NRW_F(NGU_BLK_VIEW, v.vp_centre, NRW_C_FLOAT), NRW_F(NGU_BLK_VIEW, v.off, NRW_C_FLOAT),
    NRW_F(NGU_BLK_VIEW, v.scissor, NRW_C_EXACT), NRW_F(NGU_BLK_VIEW, v.depth_range, NRW_C_FLOAT),
    NRW_F(NGU_BLK_VIEW, v.min_z, NRW_C_FLOAT), NRW_F(NGU_BLK_VIEW, v.max_z, NRW_C_FLOAT),
    NRW_F(NGU_BLK_LIGHT, l.emissive, NRW_C_COLOUR8), NRW_F(NGU_BLK_LIGHT, l.ambient, NRW_C_COLOUR8), NRW_F(NGU_BLK_LIGHT, l.diffuse, NRW_C_COLOUR8),
    NRW_F(NGU_BLK_LIGHT, l.specular, NRW_C_COLOUR8), NRW_F(NGU_BLK_LIGHT, l.update, NRW_C_EXACT), NRW_F(NGU_BLK_LIGHT, l.spec_pow, NRW_C_FLOAT),
    NRW_F(NGU_BLK_LIGHT, l.light_ambient, NRW_C_COLOUR8), NRW_F(NGU_BLK_LIGHT, l.light_mode, NRW_C_EXACT),
    NRW_LAMP(0), NRW_LAMP(1), NRW_LAMP(2), NRW_LAMP(3),
    NRW_F(NGU_BLK_TEX, t.addr, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.bw, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.w, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.h, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.format, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.swizzle, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.levels, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.clut_multi, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.func, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.alpha, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.dbl, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.env, NRW_C_COLOUR8), NRW_F(NGU_BLK_TEX, t.min_filter, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.mag_filter, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.wrap_u, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.wrap_v, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.lod_mode, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.lod_bias, NRW_C_FLOAT), NRW_F(NGU_BLK_TEX, t.uv_scale, NRW_C_FLOAT),
    NRW_F(NGU_BLK_TEX, t.uv_off, NRW_C_FLOAT), NRW_F(NGU_BLK_TEX, t.map_mode, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.proj_mode, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.shade_ls, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.clut_addr, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.clut_blocks, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.clut_format, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.clut_shift, NRW_C_EXACT), NRW_F(NGU_BLK_TEX, t.clut_mask, NRW_C_EXACT),
    NRW_F(NGU_BLK_TEX, t.clut_start, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.enable, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.blend_op, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.blend_src, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.blend_dst, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.blend_fix_src, NRW_C_COLOUR8), NRW_F(NGU_BLK_RASTER, r.blend_fix_dst, NRW_C_COLOUR8),
    NRW_F(NGU_BLK_RASTER, r.alpha_func, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.alpha_ref, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.alpha_mask, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.depth_func, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.depth_write, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.stencil_func, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.stencil_ref, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.stencil_mask, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.stencil_fail, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.stencil_zfail, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.stencil_zpass, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.pixel_mask, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.color_func, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.color_ref, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.color_mask, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.logic_op, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.fog_color, NRW_C_COLOUR8),
    NRW_F(NGU_BLK_RASTER, r.fog_far, NRW_C_FLOAT), NRW_F(NGU_BLK_RASTER, r.fog_dist, NRW_C_FLOAT), NRW_F(NGU_BLK_RASTER, r.front_face, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.shade_model, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.fbp, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.fbw, NRW_C_EXACT),
    NRW_F(NGU_BLK_RASTER, r.psm, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.zbp, NRW_C_EXACT), NRW_F(NGU_BLK_RASTER, r.zbw, NRW_C_EXACT),
};
#define NRW_NFIELDS (sizeof nrw_field_table / sizeof nrw_field_table[0])
_Static_assert(NRW_NFIELDS < 200u, "field ids below the special ids");
const nrw_field *nrw_fields(unsigned *n){ *n = (unsigned)NRW_NFIELDS; return nrw_field_table; }
/* special field ids (rate limit keys) after the table's */
enum { NRW_FID_HDR = 200, NRW_FID_COUNT = 220, NRW_FID_VTX, NRW_FID_IDX, NRW_FID_TEX, NRW_FID_TEXVER, NRW_FID_GUEST, NRW_FID_CPU, NRW_FID_N = 256 };
static const nrw_field *nrw_field_at(uint32_t off){
    for (unsigned i = 0; i < NRW_NFIELDS; i++)
        if (off >= nrw_field_table[i].off && off < (uint32_t)nrw_field_table[i].off + nrw_field_table[i].bytes) return &nrw_field_table[i];
    return NULL;
}

/* ---- classes --------------------------------------------------------------- */
static int nrw_float_same(uint32_t a, uint32_t b){
    if (a == b) return 1;
    float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4);
    if (x != x || y != y) return 0;
    if (x == y) return 1;   /* +0 / -0 */
    float m = fabsf(x) > fabsf(y) ? fabsf(x) : fabsf(y);
    if (m < 1.0f) m = 1.0f;
    return fabsf(x - y) <= 1e-4f * m;
}
/* the first element (4-byte word; COLOUR8 a byte) that differs, or -1 */
static long nrw_first_diff(int cls, const uint8_t *a, const uint8_t *b, unsigned bytes){
    if (cls == NRW_C_FLOAT && !(bytes & 3u)) {
        for (unsigned i = 0; i < bytes; i += 4) { uint32_t x, y; memcpy(&x, a + i, 4); memcpy(&y, b + i, 4); if (!nrw_float_same(x, y)) return (long)(i / 4u); }
        return -1;
    }
    if (cls == NRW_C_COLOUR8) {
        for (unsigned i = 0; i < bytes; i++) { const int d = (int)a[i] - (int)b[i]; if (d > 1 || d < -1) return (long)i; }
        return -1;
    }
    if (!memcmp(a, b, bytes)) return -1;
    for (unsigned i = 0; i < bytes; i++) if (a[i] != b[i]) return (long)(i / 4u);
    return -1;
}
int nrw_cmp_bytes(int cls, const void *native, const void *guest, unsigned bytes){
    return nrw_first_diff(cls, native, guest, bytes) < 0;
}

/* ---- reports --------------------------------------------------------------- */
static void nrw_sink_stderr(const char *line){ fprintf(stderr, "%s\n", line); }
static void (*nrw_sink)(const char *) = nrw_sink_stderr;
void nrw_cmp_set_sink(void (*sink)(const char *line)){ nrw_sink = sink ? sink : nrw_sink_stderr; }
static char nrw_dump_dir[128] = "ux0:data/sho_native";
void nrw_cmp_set_dump_dir(const char *dir){ snprintf(nrw_dump_dir, sizeof nrw_dump_dir, "%s", dir ? dir : "."); }
static const char *const nrw_kind_names[5] = { "static", "lights", "skinned", "sectors", "matfx" };
static void nrw_kind_text(uint32_t kind, char *out, size_t cap){
    size_t n = 0; out[0] = 0;
    for (unsigned i = 0; i < 5; i++) if (kind >> i & 1u) n += (size_t)snprintf(out + n, n < cap ? cap - n : 0, "%s%s", n ? "+" : "", nrw_kind_names[i]);
    if (!n) snprintf(out, cap, "none");
}
static unsigned nrw_kind_index(uint32_t kind){ return kind ? (unsigned)__builtin_ctz(kind) % 5u : 0u; }
static uint8_t nrw_seen[5][3][NRW_FID_N];   /* kind, group (records / exit state / touch), field */
/* One mismatch: counted by the caller, printed once per (kind, field id). */
static void nrw_mismatch(uint32_t kind, const char *what, const char *field, unsigned fid, long rec, long elem,
                         int cls, const uint8_t *nv, const uint8_t *gv, unsigned vbytes, const nrw_ids *ids, const uint32_t *meta){
    const unsigned group = !strcmp(what, "exit") ? 1u : !strcmp(what, "touch") ? 2u : 0u;
    uint8_t *seen = &nrw_seen[nrw_kind_index(kind)][group][fid < NRW_FID_N ? fid : NRW_FID_N - 1u];
    if (*seen || nrw_st.lines >= NRW_LINES_MAX) return;
    *seen = 1; nrw_st.lines++;
    char k[48], a[32] = "-", b[32] = "-", line[384];
    nrw_kind_text(kind, k, sizeof k);
    if (nv && gv && vbytes) {
        uint32_t x = 0, y = 0; memcpy(&x, nv, vbytes < 4 ? vbytes : 4); memcpy(&y, gv, vbytes < 4 ? vbytes : 4);
        if (cls == NRW_C_FLOAT && vbytes >= 4) { float p, q; memcpy(&p, &x, 4); memcpy(&q, &y, 4); snprintf(a, sizeof a, "%.9g", (double)p); snprintf(b, sizeof b, "%.9g", (double)q); }
        else { snprintf(a, sizeof a, "%08X", (unsigned)x); snprintf(b, sizeof b, "%08X", (unsigned)y); }
    }
    const nrw_ids z = { 0 }; if (!ids) ids = &z;
    snprintf(line, sizeof line, "NRW CMP MISMATCH kind=%s what=%s field=%s rec=%ld elem=%ld native=%s guest=%s atomic=%08X resource=%08X mesh=%08X material=%08X raster=%08X frame=%llu dump=%u",
             k, what, field, rec, elem, a, b, (unsigned)ids->atomic, (unsigned)ids->resource,
             (unsigned)(meta ? meta[0] : ids->mesh), (unsigned)(meta ? meta[1] : ids->material), (unsigned)(meta ? meta[2] : ids->raster),
             (unsigned long long)nrw_frames, (unsigned)nrw_st.dumps);   /* dump: the nrw_dump_<n>.bin this unit goes to (if n < 8) */
    nrw_sink(line);
}
static unsigned nrw_cmp_field(uint32_t kind, const char *what, const nrw_field *f, unsigned fid, long rec, const uint8_t *nat, const uint8_t *gst,
                              const nrw_ids *ids, const uint32_t *meta){
    const long e = nrw_first_diff(f->cls, nat + f->off, gst + f->off, f->bytes);
    if (e < 0) return 0;
    const unsigned at = f->cls == NRW_C_COLOUR8 ? ((unsigned)e & ~3u) : (unsigned)e * 4u;
    nrw_mismatch(kind, what, f->name, fid, rec, f->cls == NRW_C_COLOUR8 ? e / 4 : e, f->cls, nat + f->off + at, gst + f->off + at, 4, ids, meta);
    return 1;
}
unsigned nrw_cmp_state(uint32_t kind, const char *what, const nrw_state *native, const nrw_state *guest, const nrw_ids *ids){
    unsigned m = 0;
    for (unsigned i = 0; i < NRW_NFIELDS; i++) m += nrw_cmp_field(kind, what, &nrw_field_table[i], i, -1, (const uint8_t *)native, (const uint8_t *)guest, ids, NULL);
    return m;
}
/* the block of one record: offset of block b in nrw_state */
static const uint32_t NRW_OFF[NGU_BLKS] = { offsetof(nrw_state, x), offsetof(nrw_state, v), offsetof(nrw_state, l), offsetof(nrw_state, t), offsetof(nrw_state, r) };
static const uint32_t NRW_SZ[NGU_BLKS] = { sizeof(ngu_xform), sizeof(ngu_view), sizeof(ngu_light_block), sizeof(ngu_texture), sizeof(ngu_raster) };
#define NRW_MEMO 512u
static struct { uint64_t a, b; uint32_t bytes, same; } nrw_memo[NRW_MEMO];
static int nrw_vertices_same(const ngu_record *n, const ngu_record *g){
    if (n->vertex_bytes != g->vertex_bytes) return 0;
    if (!n->vertex_bytes) return 1;
    if (n->vertex_version && n->vertex_version == g->vertex_version) return 1;
    if (!n->vertex_data || !g->vertex_data) return n->vertex_data == g->vertex_data;
    unsigned slot = 0;
    const int memo = n->vertex_version && g->vertex_version;   /* two immutable copies: the answer never changes */
    if (memo) {
        slot = (unsigned)((n->vertex_version * 0x9E3779B97F4A7C15ull ^ g->vertex_version) >> 55) & (NRW_MEMO - 1u);
        if (nrw_memo[slot].a == n->vertex_version && nrw_memo[slot].b == g->vertex_version && nrw_memo[slot].bytes == n->vertex_bytes) { nrw_st.vmemo++; return (int)nrw_memo[slot].same; }
    }
    nrw_st.vbytes++;
    const int same = !memcmp(n->vertex_data, g->vertex_data, n->vertex_bytes);
    if (memo) { nrw_memo[slot].a = n->vertex_version; nrw_memo[slot].b = g->vertex_version; nrw_memo[slot].bytes = n->vertex_bytes; nrw_memo[slot].same = (uint32_t)same; }
    return same;
}
static void nrw_hdr(uint32_t kind, const char *name, unsigned k, long rec, uint32_t a, uint32_t b, unsigned *m, const nrw_ids *ids, const uint32_t *meta){
    if (a == b) return;
    nrw_mismatch(kind, "rec", name, NRW_FID_HDR + k, rec, 0, NRW_C_EXACT, (const uint8_t *)&a, (const uint8_t *)&b, 4, ids, meta);
    (*m)++;
}
unsigned nrw_cmp_records(uint32_t kind, const ngu_record *native, uint32_t nn, const ngu_record *guest, uint32_t gn,
                         const nrw_ids *ids, const nrw_meta *meta){
    unsigned m = 0;
    if (nn != gn) { nrw_mismatch(kind, "count", "records", NRW_FID_COUNT, -1, 0, NRW_C_EXACT, (const uint8_t *)&nn, (const uint8_t *)&gn, 4, ids, NULL); m++; }
    const uint32_t n = nn < gn ? nn : gn;
    for (uint32_t i = 0; i < n; i++) {
        const ngu_record *a = &native[i], *b = &guest[i];
        const uint32_t *mt = meta ? meta[i] : NULL;
        const long rec = (long)i;
        nrw_hdr(kind, "kind", 0, rec, a->kind, b->kind, &m, ids, mt);
        nrw_hdr(kind, "prim", 1, rec, a->prim, b->prim, &m, ids, mt);
        nrw_hdr(kind, "count", 2, rec, a->count, b->count, &m, ids, mt);
        nrw_hdr(kind, "vtype", 3, rec, a->vtype, b->vtype, &m, ids, mt);
        nrw_hdr(kind, "vaddr", 4, rec, a->vaddr, b->vaddr, &m, ids, mt);
        nrw_hdr(kind, "iaddr", 5, rec, a->iaddr, b->iaddr, &m, ids, mt);
        nrw_hdr(kind, "vertex_bytes", 6, rec, a->vertex_bytes, b->vertex_bytes, &m, ids, mt);
        nrw_hdr(kind, "index_bytes", 7, rec, a->index_bytes, b->index_bytes, &m, ids, mt);
        for (unsigned c = 0; c < 11; c++) nrw_hdr(kind, "copy", 8, rec, a->copy[c], b->copy[c], &m, ids, mt);
        for (int bl = 0; bl < NGU_BLKS; bl++) {
            if (a->blk[bl] == b->blk[bl]) continue;
            if (!a->blk[bl] || !b->blk[bl]) { nrw_hdr(kind, "blk", 9, rec, a->blk[bl] != NULL, b->blk[bl] != NULL, &m, ids, mt); continue; }
            if (!memcmp(a->blk[bl], b->blk[bl], NRW_SZ[bl])) continue;
            static nrw_state sa, sb;   /* the two blocks at their place in a state */
            memcpy((uint8_t *)&sa + NRW_OFF[bl], a->blk[bl], NRW_SZ[bl]); memcpy((uint8_t *)&sb + NRW_OFF[bl], b->blk[bl], NRW_SZ[bl]);
            for (unsigned f = 0; f < NRW_NFIELDS; f++)
                if (nrw_field_table[f].blk == bl) m += nrw_cmp_field(kind, "blk", &nrw_field_table[f], f, rec, (const uint8_t *)&sa, (const uint8_t *)&sb, ids, mt);
        }
        if (!nrw_vertices_same(a, b)) {
            long e = 0;
            if (a->vertex_data && b->vertex_data && a->vertex_bytes == b->vertex_bytes) e = nrw_first_diff(NRW_C_EXACT, a->vertex_data, b->vertex_data, a->vertex_bytes);
            const unsigned at = e > 0 ? (unsigned)e * 4u : 0u, left = a->vertex_bytes > at ? a->vertex_bytes - at : 0u;
            nrw_mismatch(kind, "vtx", "bytes", NRW_FID_VTX, rec, e, NRW_C_EXACT, a->vertex_data && left ? (const uint8_t *)a->vertex_data + at : NULL,
                         b->vertex_data && left ? (const uint8_t *)b->vertex_data + at : NULL, left < 4 ? left : 4, ids, mt);
            m++;
        }
        if (a->index_bytes == b->index_bytes && a->index_bytes &&
            (!a->index_data || !b->index_data || memcmp(a->index_data, b->index_data, a->index_bytes))) {
            nrw_mismatch(kind, "idx", "bytes", NRW_FID_IDX, rec, 0, NRW_C_EXACT, NULL, NULL, 0, ids, mt); m++;
        }
        if (a->texture_version == b->texture_version) {
            if (a->texture_bytes != b->texture_bytes || a->texture_data != b->texture_data) {
                nrw_mismatch(kind, "tex", "data", NRW_FID_TEX, rec, 0, NRW_C_EXACT, (const uint8_t *)&a->texture_bytes, (const uint8_t *)&b->texture_bytes, 4, ids, mt); m++;
            }
        } else if (mt && (mt[3] & NRW_META_TEXTURE) && a->texture_version < b->texture_version) nrw_st.tex_new++;
        else {
            const uint32_t x = (uint32_t)a->texture_version, y = (uint32_t)b->texture_version;
            nrw_mismatch(kind, "tex", "version", NRW_FID_TEXVER, rec, 0, NRW_C_EXACT, (const uint8_t *)&x, (const uint8_t *)&y, 4, ids, mt); m++;
        }
    }
    return m;
}

/* ---- dumps ----------------------------------------------------------------- */
typedef struct {
    uint8_t kind, prim; uint16_t count; uint32_t vtype, vaddr, iaddr, copy[11];
    uint32_t vertex_bytes, index_bytes, texture_bytes, dumped_vertex_bytes;
    uint64_t vertex_version, texture_version;
} nrw_dump_rec;
/* Memory-card budget: per record at most 16 KB of vertices, per dump (both
 * sides) at most 256 KB; dumped_vertex_bytes says how much each record has. */
#define NRW_DUMP_VTX_REC 16384u
#define NRW_DUMP_VTX_ALL (256u << 10)
static uint32_t nrw_dump_left;
static void nrw_dump_records(FILE *f, const ngu_record *r, uint32_t n){
    fwrite(&n, 4, 1, f);
    for (uint32_t i = 0; i < n; i++) {
        nrw_dump_rec d; memset(&d, 0, sizeof d);
        d.kind = r[i].kind; d.prim = r[i].prim; d.count = r[i].count; d.vtype = r[i].vtype; d.vaddr = r[i].vaddr; d.iaddr = r[i].iaddr;
        memcpy(d.copy, r[i].copy, sizeof d.copy);
        d.vertex_bytes = r[i].vertex_bytes; d.index_bytes = r[i].index_bytes; d.texture_bytes = r[i].texture_bytes;
        uint32_t vb = r[i].vertex_data ? r[i].vertex_bytes : 0u;
        if (vb > NRW_DUMP_VTX_REC) vb = NRW_DUMP_VTX_REC;
        if (vb > nrw_dump_left) vb = nrw_dump_left;
        nrw_dump_left -= vb;
        d.dumped_vertex_bytes = vb;
        d.vertex_version = r[i].vertex_version; d.texture_version = r[i].texture_version;
        fwrite(&d, sizeof d, 1, f);
        for (int b = 0; b < NGU_BLKS; b++) {
            static const uint8_t zero[sizeof(ngu_light_block)];
            fwrite(r[i].blk[b] ? r[i].blk[b] : (const void *)zero, NRW_SZ[b], 1, f);
        }
        if (d.dumped_vertex_bytes) fwrite(r[i].vertex_data, d.dumped_vertex_bytes, 1, f);
        if (r[i].index_data && r[i].index_bytes) fwrite(r[i].index_data, r[i].index_bytes, 1, f);
    }
}
/* nrw_dump_<n>.bin: "NRWD", version 1, kind, the eight id words, then the
 * native and the guest records (each: count, then per record the header
 * above, the five blocks, up to 64 KB of vertices, the indices), then the
 * unit's working state, ngu's exit state and both touch masks. */
static void nrw_dump(const nrw_unit *u, const ngu_record *gst, uint32_t gn, const nrw_state *after, const uint8_t *after_touch){
    if (nrw_st.dumps >= NRW_DUMPS_MAX) return;
    char path[192]; snprintf(path, sizeof path, "%s/nrw_dump_%u.bin", nrw_dump_dir, (unsigned)nrw_st.dumps);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    nrw_st.dumps++; nrw_dump_left = NRW_DUMP_VTX_ALL;
    const uint32_t head[3] = { 0x4457524Eu, 1u, u->kind };
    fwrite(head, sizeof head, 1, f); fwrite(&u->ids, sizeof u->ids, 1, f);
    uint32_t nn = 0; const ngu_record *nat = nrw_side_records(u, &nn);
    nrw_dump_records(f, nat, nn); nrw_dump_records(f, gst, gn);
    fwrite(&u->s, sizeof u->s, 1, f); fwrite(after, sizeof *after, 1, f);
    fwrite(u->touch, sizeof u->touch, 1, f); fwrite(after_touch, sizeof u->touch, 1, f);
    fclose(f);
    char line[320]; snprintf(line, sizeof line, "NRW CMP DUMP %s records=%u/%u atomic=%08X resource=%08X frame=%llu", path, (unsigned)nn, (unsigned)gn,
                             (unsigned)u->ids.atomic, (unsigned)u->ids.resource, (unsigned long long)nrw_frames); nrw_sink(line);
}

/* ---- the compare session ---------------------------------------------------- */
static struct {
    int active, touch_live;
    uint64_t serial;
    ngu_mark mark;
    uint64_t stats[12];
    nrw_state entry; uint8_t entry_touch[sizeof(nrw_state)];
    psp_cpu_state cpu;
} C;
static nrw_state nrw_after; static uint8_t nrw_after_touch[sizeof(nrw_state)];
int nrw_cmp_open(nrw_unit *u, uint32_t kind, const nrw_ids *ids){
    if (C.active) { nrw_st.abandoned++; return 0; }
    C.serial = psp_mem_write_serial();
    memcpy(&C.cpu, &psp_cpu, sizeof C.cpu);
    ngu_state_snapshot(&C.entry, C.entry_touch, &C.touch_live);
    C.mark = ngu_list_mark();
    memcpy(C.stats, ngu_stats, sizeof C.stats);
    nrw_unit_open(u, kind, ids, NRW_PLAN_COMPARE);
    C.active = 1;
    return 1;
}
int nrw_cmp_native_done(nrw_unit *u, int status){
    if (!C.active) return 0;
    const uint64_t serial = psp_mem_write_serial();
    const int guest = serial != C.serial, cpu = memcmp(&C.cpu, &psp_cpu, sizeof C.cpu) != 0;
    int live = 0;
    ngu_state_snapshot(&nrw_after, nrw_after_touch, &live);
    const ngu_mark mark = ngu_list_mark();
    const int ngu = memcmp(&nrw_after, &C.entry, sizeof C.entry) || memcmp(nrw_after_touch, C.entry_touch, sizeof C.entry_touch) ||
                    live != C.touch_live || mark.list != C.mark.list || mark.n != C.mark.n || mark.epoch != C.mark.epoch ||
                    memcmp(C.stats, ngu_stats, sizeof C.stats);
    if (guest || cpu || ngu) {
        C.active = 0; nrw_st.mutations++;
        nrw_mask &= ~u->kind;   /* off for the session: only compare frames get here */
        char k[48], line[256]; nrw_kind_text(u->kind, k, sizeof k);
        snprintf(line, sizeof line, "NRW CMP MUTATION kind=%s guest=%d cpu=%d ngu=%d serial=%llu/%llu atomic=%08X resource=%08X mask=%02X",
                 k, guest, cpu, ngu, (unsigned long long)C.serial, (unsigned long long)serial, (unsigned)u->ids.atomic, (unsigned)u->ids.resource, (unsigned)nrw_mask);
        nrw_sink(line);
        return 0;
    }
    if (status != NRW_DONE) { C.active = 0; nrw_st.fallbacks++; return 0; }
    if (nrw_side_overflow(u) || u->exit.overflow || u->failed) { C.active = 0; nrw_st.overflow++; return 0; }
    return 1;
}
static unsigned nrw_cmp_exits(const nrw_unit *u, const nrw_exit_item *items, uint32_t n, int cpu){
    unsigned m = 0;
    for (uint32_t i = 0; i < n; i++) {
        const nrw_exit_item *w = &items[i];
        const uint8_t *nat = u->exit.data + w->off;
        const uint8_t *now = cpu ? (const uint8_t *)&psp_cpu + w->addr : psp_mem_read_ptr(w->addr, w->bytes);
        static uint8_t got[NRW_EXIT_BYTES];
        if (!now) { memset(got, 0, w->bytes); } else memcpy(got, now, w->bytes);
        for (uint32_t k = i + 1; k < n; k++) {   /* bytes a later declared write covers are that one's to check */
            const nrw_exit_item *l = &items[k];
            const uint64_t lo = w->addr > l->addr ? w->addr : l->addr, hi = (uint64_t)w->addr + w->bytes < (uint64_t)l->addr + l->bytes ? (uint64_t)w->addr + w->bytes : (uint64_t)l->addr + l->bytes;
            for (uint64_t a = lo; a < hi; a++) got[a - w->addr] = nat[a - w->addr];
        }
        const int cls = (w->cls == NRW_C_FLOAT && (w->bytes & 3u)) ? NRW_C_EXACT : (int)w->cls;
        const long e = nrw_first_diff(cls, nat, got, w->bytes);
        if (e < 0) continue;
        const unsigned at = cls == NRW_C_COLOUR8 ? (unsigned)e & ~3u : (unsigned)e * 4u;
        char field[32]; snprintf(field, sizeof field, cpu ? "cpu+%u" : "%08X", (unsigned)w->addr);
        nrw_mismatch(u->kind, cpu ? "cpu" : "guest", field, cpu ? NRW_FID_CPU : NRW_FID_GUEST, -1, e, cls, nat + at, got + at,
                     w->bytes - at < 4u ? w->bytes - at : 4u, &u->ids, NULL);
        m++;
    }
    return m;
}
int nrw_cmp_close(nrw_unit *u){
    if (!C.active) return 0;
    C.active = 0;
    uint32_t gn = 0, nn = 0;
    const ngu_record *gst = ngu_list_since(&C.mark, &gn);
    if (!gst) { nrw_st.abandoned++; return 0; }
    const ngu_record *nat = nrw_side_records(u, &nn);
    unsigned m = nrw_cmp_records(u->kind, nat, nn, gst, gn, &u->ids, nrw_side_meta(u));
    int live = 0;
    ngu_state_snapshot(&nrw_after, nrw_after_touch, &live);
    m += nrw_cmp_state(u->kind, "exit", &u->s, &nrw_after, &u->ids);
    if (live && C.touch_live) {
        for (uint32_t i = 0; i < sizeof(nrw_state); i++) {
            const uint8_t want = (uint8_t)(C.entry_touch[i] | u->touch[i]);
            if (want == nrw_after_touch[i]) continue;
            const nrw_field *f = nrw_field_at(i);
            nrw_mismatch(u->kind, "touch", f ? f->name : "?", f ? (unsigned)(f - nrw_field_table) : 0u, -1, f ? (long)(i - f->off) : (long)i,
                         NRW_C_EXACT, &want, &nrw_after_touch[i], 1, &u->ids, NULL);
            m++;
        }
    }
    m += nrw_cmp_exits(u, u->exit.w, u->exit.nw, 0);
    m += nrw_cmp_exits(u, u->exit.c, u->exit.nc, 1);
    nrw_st.units++; nrw_st.records += gn;
    if (m) { nrw_st.mismatched++; nrw_blacklist_add(u->ids.resource); nrw_dump(u, gst, gn, &nrw_after, nrw_after_touch); }
    else nrw_st.equal++;
    return (int)m;
}
const nrw_cmp_stats *nrw_cmp_counters(void){ return &nrw_st; }

/* ---- reports ----------------------------------------------------------------- */
/* The spare ids as the seams use them (nrw.h is frozen; the names live here):
 *   SPARE0 08951530  the skin palette of a guest node (T[6] 08952724)
 *   SPARE1 0897E100, SPARE2 0898A534 (static_model_native.c, model_geometry_native.c)
 *   SPARE3 08982E6C  the mesh draws of rw189.c and model_geometry_native.c
 *   SPARE4 0896B728 for a world sector (object type != 1: not a unit, stays
 *          guest); the old entries it reaches (0896BCC8, rw189, rw_material,
 *          rw_mesh_header, 0897E100, 0898A534, 08982E6C) are not counted, so
 *          their names prove the units alone
 *   SPARE5 08951530_prepare: the palette the walk's prepare runs for a skinned
 *          unit (hot_a_native.c hot_nrw_prepare): stays guest by design
 * In mode 1 everything but world_scene, sector_0896B728 and 08951530_prepare
 * should be ~0 (what is left is the units PERF NRW_WALK counts as guest).
 * DRAW_ARRAY, WORLD_DRAW and MATFX have no seam: printed only when nonzero. */
static const char *const nrw_old_names[NRW_OLD_N] = {
    "0896E108", "0896B728", "0896BCC8", "rw189", "08952790", "089534A8", "0896E3E0", "0896C14C", "rw_material", "rw_mesh_header",
    "draw_array", "world_scene", "world_draw", "matfx", "08951530", "0897E100", "0898A534", "08982E6C", "sector_0896B728", "08951530_prepare"
};
uint32_t nrw_old_sector;   /* nonzero inside a world sector's 0896B728 (static_model_native.c) */
void nrw_cmp_report(void){
    char line[768];
    nrw_st.reports++;
    snprintf(line, sizeof line, "PERF NRW_CMP mode=%d mask=%02X frames=%llu units=%llu equal=%llu mismatched=%llu records=%llu mutations=%llu fallbacks=%llu "
             "abandoned=%llu overflow=%llu tex_new=%llu vbytes=%llu vmemo=%llu lines=%llu dumps=%llu blacklisted=%llu",
             nrw_mode_v, (unsigned)nrw_mask, (unsigned long long)nrw_frames, (unsigned long long)nrw_st.units, (unsigned long long)nrw_st.equal,
             (unsigned long long)nrw_st.mismatched, (unsigned long long)nrw_st.records, (unsigned long long)nrw_st.mutations,
             (unsigned long long)nrw_st.fallbacks, (unsigned long long)nrw_st.abandoned, (unsigned long long)nrw_st.overflow,
             (unsigned long long)nrw_st.tex_new, (unsigned long long)nrw_st.vbytes, (unsigned long long)nrw_st.vmemo,
             (unsigned long long)nrw_st.lines, (unsigned long long)nrw_st.dumps, (unsigned long long)nrw_st.blacklisted);
    nrw_sink(line);
    int n = snprintf(line, sizeof line, "PERF NRW_OLD frames=%llu", (unsigned long long)nrw_frames);
    for (unsigned i = 0; i < NRW_OLD_N && n < (int)sizeof line - 32; i++) {
        const int quiet = i == NRW_OLD_DRAW_ARRAY || i == NRW_OLD_WORLD_DRAW || i == NRW_OLD_MATFX;
        if (nrw_old_hits[i] || !quiet) n += snprintf(line + n, sizeof line - (size_t)n, " %s=%u", nrw_old_names[i], (unsigned)nrw_old_hits[i]);
    }
    nrw_sink(line);
    memset(nrw_old_hits, 0, sizeof nrw_old_hits);
}
void nrw_frame(void){
    nrw_frames++; nrw_st.frames = nrw_frames;
    const uint64_t now = sho_pool_us();
    if (!nrw_report_at) nrw_report_at = now + NRW_REPORT_US;
    else if (now >= nrw_report_at) { nrw_cmp_report(); nrw_report_at = now + NRW_REPORT_US; }
}
