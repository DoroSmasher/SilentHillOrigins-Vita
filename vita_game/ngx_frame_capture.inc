/* N2 diagnostic: ordinary-frame inputs, never partial GPU readbacks.
 * Bounded CPU-only two-slot history (8 MiB each), capture builds only.
 * Keep the preceding inputs: the display copy at the head of frame N reads
 * the scene from N-1. A request must save that frame as well as current N.
 * No GPU command/wait, file write or logging on the submission path;
 * texture getters only inspect the bound descriptor. */
#define NGX_N2_CAP (8u<<20)
typedef struct { uint8_t *bytes;unsigned used,overflow,frame,record,records,draws,requested; } ngx_n2_frame;
static ngx_n2_frame ngx_n2,ngx_n2_previous;
static struct {const void *source,*saved;unsigned bytes,w,h,stride;} ngx_n2_images[256];
static unsigned ngx_n2_nimages;
#ifdef SHO_N2_BENCH
/* Bench mode (build env SHO_BENCH_REC=1, bench/sho_rec_n2.h): only frames the
 * F1 recorder tagged, into the recorder's slots, as N2 v2 (blobs). Nothing
 * runs in a frame that is not tagged in the armed range: one compare. The
 * recorder writes the files on the game thread; here no file, no log line, no
 * wait. The data is the same v1 data at the same points (ngx_n2_record,
 * ngx_n2_draw, ngx_n2_image), only the encoding differs. */
#ifdef SHO_N1_FLOW
#error "SHO_N2_BENCH (SHO_BENCH_REC) and SHO_N1_FLOW are separate N2 modes"
#endif
#include "bench/sho_rec_n2.h"
sho_rec_n2_slot sho_rec_n2_slot_v[SHO_REC_N2_SLOTS];
_Atomic uint32_t sho_rec_n2_missed;
static _Atomic uint32_t ngx_n2_arm_lo,ngx_n2_arm_hi,ngx_n2_arm_session;
static sho_rec_blob_store ngx_n2_store;
static sho_rec_n2_frame ngx_n2f;
void sho_rec_n2_arm(uint32_t session,uint32_t lo,uint32_t hi){
    atomic_store_explicit(&ngx_n2_arm_lo,0,memory_order_release);
    atomic_store_explicit(&ngx_n2_arm_hi,hi,memory_order_relaxed);
    atomic_store_explicit(&ngx_n2_arm_session,session,memory_order_relaxed);
    atomic_store_explicit(&ngx_n2_arm_lo,lo,memory_order_release);
}
static void ngx_n2_bench_begin(uint32_t tag,unsigned frame){
    ngx_n2f.slot=NULL;ngx_n2.requested=0;
    const uint32_t lo=atomic_load_explicit(&ngx_n2_arm_lo,memory_order_acquire);
    if(!lo||tag<lo)return;
    const uint32_t hi=atomic_load_explicit(&ngx_n2_arm_hi,memory_order_relaxed),session=atomic_load_explicit(&ngx_n2_arm_session,memory_order_relaxed);
    if(tag>hi)return;
    ngx_n2.requested=sho_rec_n2_begin(&ngx_n2f,sho_rec_n2_slot_v,SHO_REC_N2_SLOTS,&ngx_n2_store,tag,session,frame,&sho_rec_n2_missed);
}
static void ngx_n2_bench_end(void){sho_rec_n2_end(&ngx_n2f);ngx_n2.requested=0;}
static void ngx_n2_bench_record(const ngu_record *r,unsigned index){sho_rec_n2_record(&ngx_n2f,r,index);}
static void ngx_n2_bench_draw(const ngu_record *r,const ngx_vfmt *f,const void *vp,const uint16_t *ix,
        unsigned n,unsigned nv,unsigned prim,const SceGxmTexture *tex,int textured){
    if(!ngx_n2f.slot)return;
    const unsigned verts=prim==6?n/6*4:nv;
    const uint64_t vb=(uint64_t)verts*f->stride,ib=(uint64_t)n*2;
    if(vb>NGX_N2_CAP||ib>NGX_N2_CAP||vb+ib>NGX_N2_CAP){ngx_n2f.w.overflow++;return;}
    const uint32_t info[18]={prim,n,verts,f->stride,(uint32_t)f->off_w,(uint32_t)f->off_t,
        (uint32_t)f->off_c,(uint32_t)f->off_n,(uint32_t)f->off_p,
        textured,ngx_smap_pass,NL.beam,NL.active,NL.shadow_frame,ngx_smap_drawn,r->vtype,(uint32_t)vb,(uint32_t)ib};
    sho_rec_n2_draw(&ngx_n2f,r,info,tex,sizeof(SceGxmTexture),ngx_lp.light_vp,sizeof ngx_lp.light_vp,vp,ix);
    /* decoded 2D images (text glyphs), as ngx_n2_image: CPU-owned linear RGBA only */
    if(!textured||ngx_tex_target||!(r->vtype&(1u<<23)))return;
    const void *pixels=sceGxmTextureGetData(tex);
    const unsigned w=sceGxmTextureGetWidth(tex),h=sceGxmTextureGetHeight(tex),stride=sceGxmTextureGetStride(tex);
    const uint64_t bytes=(uint64_t)stride*h;
    if(!pixels||!w||!h||w>1024||h>512||stride<w*4u||bytes>NGX_N2_CAP){ngx_n2f.w.overflow++;return;}
    const ngu_texture *t=r->blk[NGU_BLK_TEX];
    const uint32_t info8[8]={t->addr[0],(uint32_t)t->format,w,h,stride,(uint32_t)bytes,(uint32_t)(uintptr_t)pixels,0};
    sho_rec_n2_image(&ngx_n2f,info8,pixels);
}
#endif
static uint8_t *ngx_n2_chunk(unsigned kind,unsigned size){
    if(!ngx_n2.bytes)return NULL;
    const uint64_t total=12ull+size;
    if(total>NGX_N2_CAP-ngx_n2.used){ngx_n2.overflow++;return NULL;}
    uint32_t h[3]={kind,ngx_n2.record,size};
    uint8_t *p=ngx_n2.bytes+ngx_n2.used;memcpy(p,h,sizeof h);
    ngx_n2.used+=(unsigned)total;return p+sizeof h;
}
static void __attribute__((unused)) ngx_n2_begin(int active,unsigned frame){   /* unused in bench mode */
    if(!ngx_n2.bytes)ngx_n2.bytes=malloc(NGX_N2_CAP);
    ngx_n2.used=24;ngx_n2.requested=active!=0;
    ngx_n2_nimages=0;
    ngx_n2.overflow=ngx_n2.records=ngx_n2.draws=0;ngx_n2.frame=frame;
}
static void ngx_n2_record(const ngu_record *r,unsigned index){
#ifdef SHO_N2_BENCH
    ngx_n2_bench_record(r,index);return;
#endif
    ngx_n2.record=index;
    if(!ngx_n2.bytes)return;
    const unsigned sizes[5]={sizeof(ngu_xform),sizeof(ngu_view),sizeof(ngu_light_block),sizeof(ngu_texture),sizeof(ngu_raster)};
    uint32_t info[22]={r->kind,r->prim,r->count,r->vtype,r->vaddr,r->iaddr};
    memcpy(info+6,r->copy,sizeof r->copy);memcpy(info+17,sizes,sizeof sizes);
    unsigned size=sizeof info;for(unsigned i=0;i<5;i++)size+=sizes[i];
    uint8_t *p=ngx_n2_chunk(1,size);if(!p)return;
    memcpy(p,info,sizeof info);p+=sizeof info;
    for(unsigned i=0;i<5;i++){memcpy(p,r->blk[i],sizes[i]);p+=sizes[i];}
    ngx_n2.records++;
}
/* Actual decoded 2D textures include text glyphs. Copy CPU-owned linear
 * RGBA only; never read a live render target before the existing Finish.
 * Byte-compare duplicates so reuse of the same address cannot hide a change. */
static void ngx_n2_image(const ngu_record *r,const SceGxmTexture *tex){
    if(ngx_tex_target||!(r->vtype&(1u<<23)))return;
    const void *pixels=sceGxmTextureGetData(tex);
    const unsigned w=sceGxmTextureGetWidth(tex),h=sceGxmTextureGetHeight(tex),stride=sceGxmTextureGetStride(tex);
    const uint64_t bytes=(uint64_t)stride*h;
    if(!pixels||!w||!h||w>1024||h>512||stride<w*4u||bytes>NGX_N2_CAP){ngx_n2.overflow++;return;}
    for(unsigned i=0;i<ngx_n2_nimages;i++){
        if(ngx_n2_images[i].source==pixels&&ngx_n2_images[i].bytes==bytes&&
           ngx_n2_images[i].w==w&&ngx_n2_images[i].h==h&&ngx_n2_images[i].stride==stride&&
           !memcmp(ngx_n2_images[i].saved,pixels,(size_t)bytes))return;
    }
    if(ngx_n2_nimages==256){ngx_n2.overflow++;return;}
    const ngu_texture *t=r->blk[NGU_BLK_TEX];
    const uint32_t info[8]={t->addr[0],(uint32_t)t->format,w,h,stride,(uint32_t)bytes,(uint32_t)(uintptr_t)pixels,0};
    uint8_t *p=ngx_n2_chunk(3,sizeof info+(unsigned)bytes);if(!p)return;
    memcpy(p,info,sizeof info);p+=sizeof info;memcpy(p,pixels,(size_t)bytes);
    const unsigned i=ngx_n2_nimages++;
    ngx_n2_images[i].source=pixels;ngx_n2_images[i].saved=p;ngx_n2_images[i].bytes=(unsigned)bytes;
    ngx_n2_images[i].w=w;ngx_n2_images[i].h=h;ngx_n2_images[i].stride=stride;
}
static void ngx_n2_draw(const ngu_record *r,const ngx_vfmt *f,const void *vp,const uint16_t *ix,
        unsigned n,unsigned nv,unsigned prim,const SceGxmTexture *tex,int textured){
#ifdef SHO_N2_BENCH
    ngx_n2_bench_draw(r,f,vp,ix,n,nv,prim,tex,textured);return;
#endif
    if(!ngx_n2.bytes)return;
    unsigned verts=prim==6?n/6*4:nv;
    uint64_t vb=(uint64_t)verts*f->stride,ib=(uint64_t)n*2;
    if(vb>NGX_N2_CAP||ib>NGX_N2_CAP||vb+ib>NGX_N2_CAP){ngx_n2.overflow++;return;}
    uint32_t info[18]={prim,n,verts,f->stride,(uint32_t)f->off_w,(uint32_t)f->off_t,
        (uint32_t)f->off_c,(uint32_t)f->off_n,(uint32_t)f->off_p,
        textured,ngx_smap_pass,NL.beam,NL.active,NL.shadow_frame,ngx_smap_drawn,r->vtype,(uint32_t)vb,(uint32_t)ib};
    const unsigned sizes[5]={sizeof(ngu_xform),sizeof(ngu_view),sizeof(ngu_light_block),sizeof(ngu_texture),sizeof(ngu_raster)};
    unsigned size=sizeof info+sizeof(SceGxmTexture)+sizeof ngx_lp.light_vp+(unsigned)(vb+ib);
    for(unsigned i=0;i<5;i++)size+=sizes[i];
    uint8_t *p=ngx_n2_chunk(2,size);if(!p)return;
    memcpy(p,info,sizeof info);p+=sizeof info;
    if(textured)memcpy(p,tex,sizeof *tex);else memset(p,0,sizeof *tex);p+=sizeof *tex;
    memcpy(p,ngx_lp.light_vp,sizeof ngx_lp.light_vp);p+=sizeof ngx_lp.light_vp;
    for(unsigned i=0;i<5;i++){memcpy(p,r->blk[i],sizes[i]);p+=sizes[i];}
    memcpy(p,vp,(size_t)vb);p+=(unsigned)vb;memcpy(p,ix,(size_t)ib);
    ngx_n2.draws++;
    if(textured)ngx_n2_image(r,tex);
}
static void ngx_n2_save(const ngx_n2_frame *frame){
    static unsigned last_saved;
    if(!frame->bytes||!frame->used||frame->frame<=last_saved)return;
    /* Keep previous launches' archives too: never overwrite an existing name. */
    char path[128];static unsigned sequence;
    for(;;){
        snprintf(path,sizeof path,"ux0:data/sho_native/n2-%03u-%06u-frame.bin",frame->frame,sequence++);
        FILE *old=fopen(path,"rb");if(!old)break;fclose(old);
    }
    unsigned wrote=0;int closed=-1;FILE *f=fopen(path,"wb");
    if(f){wrote=(unsigned)fwrite(frame->bytes,1,frame->used,f);closed=fclose(f);}
    fprintf(stderr,"NGX N2 frame=%u file=%s records=%u draws=%u bytes=%u expected=%u overflow=%u closed=%d cap=%u\n",
        frame->frame,path,frame->records,frame->draws,wrote,frame->used,frame->overflow,closed,NGX_N2_CAP);
    if(wrote==frame->used&&closed==0)last_saved=frame->frame;
}
static void ngx_n2_end(void){
#ifdef SHO_N2_BENCH
    ngx_n2_bench_end();return;
#endif
    if(!ngx_n2.bytes){
        if(ngx_n2.requested)fprintf(stderr,"NGX N2 unavailable frame=%u allocation_failed=1 cap=%u\n",ngx_n2.frame,NGX_N2_CAP);
        return;
    }
    uint32_t head[6]={0x3243474Eu,1,ngx_n2.frame,ngx_n2.used,ngx_n2.records,ngx_n2.draws};
    memcpy(ngx_n2.bytes,head,sizeof head);
    if(ngx_n2.requested){ngx_n2_save(&ngx_n2_previous);ngx_n2_save(&ngx_n2);}
    uint8_t *reuse=ngx_n2_previous.bytes;
    ngx_n2_previous=ngx_n2;
    memset(&ngx_n2,0,sizeof ngx_n2);ngx_n2.bytes=reuse;
}
