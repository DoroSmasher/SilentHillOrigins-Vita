/* N1: one closed capture of the real scene->screen draw. CPU file output only,
 * after the existing diagnostic frame has drained its GXM scene. No transfer
 * command, GPU allocation, thread or change to ordinary frames. */
static unsigned ngx_n1_frame, ngx_n1_active;
static float ngx_n1_uv[4];
static void ngx_n1_file(const char *part, const void *data, size_t bytes){
    char path[160];
    snprintf(path, sizeof path, "ux0:data/sho_native/n1-%03u-%s.bin", ngx_n1_frame, part);
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "N1 CAPTURE open_failed=%s\n", path); return; }
    const size_t written = fwrite(data, 1, bytes, f);
    const int closed = fclose(f);
    fprintf(stderr, "N1 CAPTURE file=%s bytes=%u expected=%u closed=%d\n", path, (unsigned)written, (unsigned)bytes, closed);
}
static void ngx_n1_target(const char *part, const ngx_target *t){
    if (!t || !t->pixels) return;
    ngx_n1_file(part, t->pixels, (size_t)t->pitch * t->h * (unsigned)scale * 4);
}
static void ngx_n1_before(const ngu_record *rec){
    ngx_n1_frame = (unsigned)ngx_stat[7]; ngx_n1_active = 1;
    /* The previous native frame is already finished. Retain an explicit drain
     * here because this is the diagnostic step frame, never the normal path. */
    ngx_end_scene(); sceGxmFinish(ctx);
    const ngu_texture *tx = rec->blk[NGU_BLK_TEX];
    unsigned x, y; ngx_target *src = ngx_containing(tx->addr[0], &x, &y);
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    ngx_target *dst = ngx_find_layout(r->fbp, r->fbw, r->psm == 3 ? 4 : 2);
    ngx_n1_target("source-before", src); ngx_n1_target("dest-before", dst);
    fprintf(stderr, "N1 COPY_BEGIN frame=%u tex=%08X fbp=%08X psm=%d fbw=%u\n", ngx_n1_frame, tx->addr[0], r->fbp, r->psm, r->fbw);
}
static void ngx_n1_draw(const ngu_record *rec, const ngx_vfmt *f, const void *vertices,
                         const uint16_t *indices, unsigned count, unsigned vertices_count,
                         const SceGxmTexture *tex){
    if (!ngx_n1_active) return;
    ngx_n1_file("vertices", vertices, (size_t)vertices_count * f->stride);
    ngx_n1_file("indices", indices, (size_t)count * 2);
    ngx_n1_file("texture", tex, sizeof *tex);
    static const unsigned sizes[NGU_BLKS] = { sizeof(ngu_xform), sizeof(ngu_view), sizeof(ngu_light_block), sizeof(ngu_texture), sizeof(ngu_raster) };
    for (unsigned i = 0; i < NGU_BLKS; i++) { char name[24]; snprintf(name, sizeof name, "state-%u", i); ngx_n1_file(name, rec->blk[i], sizes[i]); }
    const ngu_texture *tx = rec->blk[NGU_BLK_TEX]; unsigned x, y;
    const ngx_target *src = ngx_containing(tx->addr[0], &x, &y), *dst = ngx_cur;
    char path[160]; snprintf(path, sizeof path, "ux0:data/sho_native/n1-%03u.json", ngx_n1_frame);
    FILE *out = fopen(path, "wb");
    if (out) {
        fprintf(out, "{\"frame\":%u,\"vtype\":%u,\"count\":%u,\"vertices\":%u,\"stride\":%u,\"off_uv\":%d,\"off_colour\":%d,\"off_pos\":%d,\"scale\":%d,\"uv\":[%.9g,%.9g,%.9g,%.9g],\"source\":[%u,%u,%u,%u],\"dest\":[%u,%u,%u,%u],\"source_offset\":[%u,%u]}\n",
                ngx_n1_frame, rec->vtype, count, vertices_count, f->stride, f->off_t, f->off_c, f->off_p, scale,
                ngx_n1_uv[0], ngx_n1_uv[1], ngx_n1_uv[2], ngx_n1_uv[3],
                src ? src->fbp : 0, src ? src->w : 0, src ? src->h : 0, src ? src->pitch : 0,
                dst ? dst->fbp : 0, dst ? dst->w : 0, dst ? dst->h : 0, dst ? dst->pitch : 0, src ? x : 0, src ? y : 0);
        fclose(out);
    }
}
static void ngx_n1_after(const ngu_record *rec){
    ngx_end_scene(); sceGxmFinish(ctx);
    const ngu_texture *tx = rec->blk[NGU_BLK_TEX]; const ngu_raster *r = rec->blk[NGU_BLK_RASTER];
    unsigned x, y; ngx_n1_target("source-after", ngx_containing(tx->addr[0], &x, &y));
    ngx_n1_target("dest-after", ngx_find_layout(r->fbp, r->fbw, r->psm == 3 ? 4 : 2));
    ngx_n1_active = 0;
    fprintf(stderr, "N1 COPY_END frame=%u\n", ngx_n1_frame);
}
