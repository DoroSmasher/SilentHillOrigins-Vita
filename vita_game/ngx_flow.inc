/* Capture ordinary execution, with no EndScene/Finish or file I/O at draws.
 * GPU-input sampling detects changes; absence of changes is not proof of
 * full-buffer immutability (only 16 sampled bytes per range are checked).
 * Data/file output happens after the frame's existing Finish. */
typedef struct { const uint8_t *p; uint32_t bytes,hash,kind,record; } ngx_flow_range;
static struct {
    unsigned active,frame,record,n,overflow,grain_valid;
    ngx_flow_range ranges[1024];
    uint8_t vertices[2048],indices[512];
    unsigned vertex_bytes,index_bytes,grain_slot,grain_record,stride;
    int off_p,off_t;
    float uv[4],bound_uv[4]; SceGxmTexture tex;
    ngu_texture texture; ngu_raster raster;
} ngx_flow;
static uint32_t ngx_flow_hash(const void *data,unsigned bytes){
    const uint8_t *p=data; uint32_t h=2166136261u;
    if(!bytes)return h;
    for(unsigned i=0;i<16;i++){h^=p[(uint64_t)i*(bytes-1)/15];h*=16777619u;}
    return h;
}
static void ngx_flow_begin(unsigned active,unsigned frame){
    ngx_flow.active=active;ngx_flow.frame=frame;ngx_flow.record=0;
    ngx_flow.n=ngx_flow.overflow=ngx_flow.grain_valid=0;
}
static void ngx_flow_track(const void *p,unsigned bytes,unsigned kind){
    if(!ngx_flow.active||!p||!bytes)return;
    if(ngx_flow.n==1024){ngx_flow.overflow++;return;}
    ngx_flow_range *q=&ngx_flow.ranges[ngx_flow.n++];
    *q=(ngx_flow_range){p,bytes,ngx_flow_hash(p,bytes),kind,ngx_flow.record};
}
static void ngx_flow_draw(const ngu_record *rec,const ngx_vfmt *f,const void *vp,
        const uint16_t *ix,unsigned n,unsigned nv,int prim,const SceGxmTexture *tex,int textured){
    if(!ngx_flow.active)return;
    unsigned vb=(prim==6 ? n/6*4 : nv)*f->stride;
    ngx_flow_track(vp,vb,0);ngx_flow_track(ix,n*2,1);
    const ngu_texture *tx=rec->blk[NGU_BLK_TEX];
    if(!textured||tx->addr[0]!=0x08D49240u||!ngx_grain_src||
       tx->format!=4||tx->w[0]!=7||tx->h[0]!=7)return;
    /* ngx_grain() selected exactly this slot earlier in this draw. */
    const unsigned slot=(unsigned)(ngx_stat[7]%NGX_GRAIN_SLOTS);
    if(!ngx_grain_px[slot]||sceGxmTextureGetData(tex)!=ngx_grain_px[slot])return;
    ngx_flow_track(ngx_grain_px[slot],256*256*4,2);
    ngx_flow.grain_valid=1;ngx_flow.grain_slot=slot;
    ngx_flow.tex=*tex;ngx_flow.texture=*tx;
    memcpy(ngx_flow.uv,ngx_flow.bound_uv,sizeof ngx_flow.uv);
    ngx_flow.raster=*(const ngu_raster *)rec->blk[NGU_BLK_RASTER];
    ngx_flow.vertex_bytes=vb<=sizeof ngx_flow.vertices?vb:0;
    ngx_flow.index_bytes=n*2<=sizeof ngx_flow.indices?n*2:0;
    if(ngx_flow.vertex_bytes)memcpy(ngx_flow.vertices,vp,vb);
    if(ngx_flow.index_bytes)memcpy(ngx_flow.indices,ix,n*2);
    ngx_flow.grain_record=ngx_flow.record;ngx_flow.stride=f->stride;
    ngx_flow.off_p=f->off_p;ngx_flow.off_t=f->off_t;
}
static void ngx_flow_file(const char *part,const void *p,unsigned bytes){
    char path[128];snprintf(path,sizeof path,"ux0:data/sho_native/n1flow-%03u-%s.bin",ngx_flow.frame,part);
    FILE *f=fopen(path,"wb");if(!f){fprintf(stderr,"NGX FLOW file_open_failed=%s\n",path);return;}
    unsigned wrote=(unsigned)fwrite(p,1,bytes,f);int closed=fclose(f);
    fprintf(stderr,"NGX FLOW file=%s bytes=%u expected=%u closed=%d\n",path,wrote,bytes,closed);
}
static void ngx_flow_end(void){
    if(!ngx_flow.active)return;
    unsigned changed=0;
    for(unsigned i=0;i<ngx_flow.n;i++){
        const ngx_flow_range *q=&ngx_flow.ranges[i];unsigned h=ngx_flow_hash(q->p,q->bytes);
        if(h!=q->hash){changed++;fprintf(stderr,"NGX FLOW CHANGED frame=%u rec=%u kind=%u bytes=%u before=%08X after=%08X\n",
            ngx_flow.frame,q->record,q->kind,q->bytes,q->hash,h);}
    }
    fprintf(stderr,"NGX FLOW END frame=%u tracked=%u changed=%u overflow=%u grain=%u mode=ordinary sampled_bytes=16\n",
        ngx_flow.frame,ngx_flow.n,changed,ngx_flow.overflow,ngx_flow.grain_valid);
    if(ngx_flow.grain_valid){
        fprintf(stderr,"NGX FLOW grain frame=%u rec=%u vbytes=%u ibytes=%u stride=%u pos=%d uv=%d\n",
            ngx_flow.frame,ngx_flow.grain_record,ngx_flow.vertex_bytes,ngx_flow.index_bytes,
            ngx_flow.stride,ngx_flow.off_p,ngx_flow.off_t);
        ngx_flow_file("grain-rgba",ngx_grain_px[ngx_flow.grain_slot],256*256*4);
        ngx_flow_file("grain-source-rgba",ngx_grain_src,128*128*4);
        ngx_flow_file("vertices",ngx_flow.vertices,ngx_flow.vertex_bytes);
        ngx_flow_file("indices",ngx_flow.indices,ngx_flow.index_bytes);
        ngx_flow_file("descriptor",&ngx_flow.tex,sizeof ngx_flow.tex);
        ngx_flow_file("texture-state",&ngx_flow.texture,sizeof ngx_flow.texture);
        ngx_flow_file("raster-state",&ngx_flow.raster,sizeof ngx_flow.raster);
        ngx_flow_file("uv",ngx_flow.uv,sizeof ngx_flow.uv);
    }
    ngx_flow.active=0;
}
