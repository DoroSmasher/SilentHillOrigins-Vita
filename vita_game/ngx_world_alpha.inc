/* W1 (Claude, 2026-10-29): world geometry's alpha test, dropped where it
 * provably cannot reject a fragment.
 *
 * In the truck frame (312) 97 of the main scene's 152 draws are opaque, lit,
 * depth-writing and alpha-tested (GREATER 128): every one runs the DISCARD
 * fragment variant, which turns off the SGX's hidden-surface removal for it.
 * The main scene is the largest GPU pass (27-36 ms a frame, fog6 GPU205).
 * In the old renderer, taking discard out of model draws (27744ff) took the
 * GPU from 164 to 96 ms a frame.
 *
 * The fragment alpha (ngx_fv_src) is c.a, or c.a * t.a with TCC RGBA; c.a is
 * the vertex colour's alpha, or the material ambient's when the vertex has no
 * colour or lighting takes ambient from the material (ngx_vsrc: ma.a). If
 * that alpha and every texel's alpha are 255, a = 255 and the test (ALWAYS,
 * GREATER ref < 255, GEQUAL) always passes: the draw is the same without it.
 * Proof per draw from the actual bytes: the texture version's pixels (once
 * per version), the vertex stream's colour alphas (cached per guest range and
 * generation), the material. No address or scene recognition.
 *
 * Only into fragment variants that already exist: no compile mid-frame.
 * Device A/B at the truck (9a71003, 64-frame blocks): 85 of ~122 alpha-tested
 * draws a frame lose the test; main pass 41.2 -> 31.1 ms GPU, NGX total
 * 103.1 -> 93.6 ms. Always on since; PERF NGX_W1 keeps the counts. */
#define NGX_W1_BLOCK 64u
static uint64_t ngx_w1_removed, ngx_w1_kept_texture, ngx_w1_kept_vertex, ngx_w1_kept_other, ngx_w1_kept_variant, ngx_w1_vertices;
static int ngx_w1_on;
static int ngx_w1_func_passes_255(const ngu_raster *r){
    if (r->alpha_mask != 255) return 0;
    return r->alpha_func == 1 || (r->alpha_func == 6 && r->alpha_ref < 255) || r->alpha_func == 7;
}
static int ngx_w1_variant_ready(unsigned key){
    for (unsigned i = 0; i < ngx_nfvars; i++) if (ngx_fvars[i].key == key) return !ngx_fvars[i].failed;
    return 0;
}
/* Every vertex colour alpha 255, read from cached memory (never the GPU copy). */
static struct { uint32_t addr, bytes; uint64_t gen; int ok; } ngx_w1_vcache[256];
#if SHO_CPUREC_W1MEMO
/* cpu/rec: a nonzero vertex_version names one immutable shared copy (ngu_vcache_get; ngx_vupload
 * already keeps its GPU copy by it), so the scan's answer for a span of it never changes. */
static struct { uint64_t version; uint32_t bytes, shape; int ok; } ngx_w1_memo[1024];
static uint64_t ngx_w1_memo_hits;
#endif
static int ngx_w1_vertex_alpha_one(const ngu_record *rec, const ngx_vfmt *f, unsigned nverts){
    const unsigned bytes = nverts * f->stride;
    if (f->off_c < 0 || !nverts) return 0;
    const uint8_t *p; uint64_t gen = 0; unsigned slot = 0;
    if (rec->vertex_data) p = rec->vertex_data;
    else {
        const uint32_t a = rec->vaddr & 0x0FFFFFFFu;
        if (!(p = psp_mem_ptr(a, bytes))) return 0;
        gen = psp_mem_range_generation(a, bytes); slot = (a >> 4 ^ bytes) & 255u;
        if (ngx_w1_vcache[slot].addr == a && ngx_w1_vcache[slot].bytes == bytes && ngx_w1_vcache[slot].gen == gen) return ngx_w1_vcache[slot].ok;
    }
#if SHO_CPUREC_W1MEMO
    const uint32_t shape = f->stride << 16 | (unsigned)f->off_c;
    const unsigned ms = ((uint32_t)rec->vertex_version * 2654435761u ^ bytes) >> 7 & 1023u;
    const int memo = rec->vertex_data && rec->vertex_version;
    if (memo && ngx_w1_memo[ms].version == rec->vertex_version && ngx_w1_memo[ms].bytes == bytes && ngx_w1_memo[ms].shape == shape) { ngx_w1_memo_hits++; return ngx_w1_memo[ms].ok; }
#endif
    int ok = 1;
    for (unsigned i = 0; i < nverts && ok; i++) ok = p[i * f->stride + (unsigned)f->off_c + 3u] == 255u;
#if SHO_CPUREC_W1MEMO
    if (memo) { ngx_w1_memo[ms].version = rec->vertex_version; ngx_w1_memo[ms].bytes = bytes; ngx_w1_memo[ms].shape = shape; ngx_w1_memo[ms].ok = ok; }
#endif
    if (!rec->vertex_data) { ngx_w1_vcache[slot].addr = rec->vaddr & 0x0FFFFFFFu; ngx_w1_vcache[slot].bytes = bytes; ngx_w1_vcache[slot].gen = gen; ngx_w1_vcache[slot].ok = ok; }
    return ok;
}
/* 1: the draw may go without its alpha test. */
static int ngx_w1_redundant(const ngu_record *rec, const ngu_raster *r, const ngu_texture *tx, const ngx_vfmt *f,
                            unsigned nverts, int textured, int texture_alpha_is_one){
    const uint32_t vt = rec->vtype; const unsigned colour = vt >> 2 & 7u;
    if (!ngx_w1_func_passes_255(r) || (vt >> 18 & 7u) || ngx_host_verts) { ngx_w1_kept_other++; return 0; }
    if (textured && tx->alpha && tx->func != 2 && (ngx_tex_target || !texture_alpha_is_one)) { ngx_w1_kept_texture++; return 0; }
    const ngu_light_block *l = rec->blk[NGU_BLK_LIGHT];
    const int lit = (r->enable >> NGU_LIGHTING & 1) && !(vt >> 23 & 1);
    const int from_vertex = colour != 0 && (!lit || (l && (l->update & 1u)));
    if (lit && (!l || (l->light_ambient >> 24) != 0xFFu)) { ngx_w1_kept_vertex++; return 0; }   /* P37: lit alpha x ambient light alpha */
    if (from_vertex) {
        if (colour != 7 || !ngx_w1_vertex_alpha_one(rec, f, nverts)) { ngx_w1_kept_vertex++; return 0; }
    } else if (!l || (l->ambient >> 24) != 0xFFu) { ngx_w1_kept_vertex++; return 0; }
    return 1;
}
static void ngx_w1_frame(void){
    const uint64_t fr = ngx_stat[7];
    const int on = 1;
    if (fr % NGX_W1_BLOCK == 0 || on != ngx_w1_on)
        fprintf(stderr, "PERF NGX_W1 frame=%llu on=%d removed=%llu vertices=%llu kept_texture=%llu kept_vertex=%llu kept_other=%llu kept_variant=%llu\n",
            (unsigned long long)fr, on, (unsigned long long)ngx_w1_removed, (unsigned long long)ngx_w1_vertices, (unsigned long long)ngx_w1_kept_texture,
            (unsigned long long)ngx_w1_kept_vertex, (unsigned long long)ngx_w1_kept_other, (unsigned long long)ngx_w1_kept_variant);
    ngx_w1_on = on;
}
