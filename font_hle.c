/* Latin PGF font HLE for Origins bring-up. Uses an offline decoded atlas of
 * PPSSPP replacement fonts. PSP glyph structures: Core/Font/PGF.h.
 * This supplies actual metrics and glyph masks; it is not Sony LIBFONT code. */
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

enum { FONT_COUNT=16, MAX_LIBS=4, MAX_OPEN=32 };
typedef struct { unsigned char info[60]; unsigned char *pixels; uint32_t code, size; } glyph;
typedef struct { unsigned char info[264]; glyph *chars; uint32_t count; } face;
typedef struct { uint32_t id, user, alloc, free; } library;
typedef struct { uint32_t id; int face_index, lib_index; } font_handle;
static face faces[FONT_COUNT];
static library libs[MAX_LIBS];
static font_handle handles[MAX_OPEN];
static int atlas_loaded;
extern void psp_unimplemented(uint32_t address, const char *what);
static uint32_t le32(const unsigned char *p) {
    return p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static uint16_t le16(const unsigned char *p) { return p[0] | ((uint16_t)p[1]<<8); }
static float f32(const unsigned char *p) { uint32_t b=le32(p); float x; memcpy(&x,&b,4); return x; }
static void load_atlas(void) {
    if (atlas_loaded) return;
    FILE *f = fopen("fonts.atlas", "rb"); unsigned char magic[8];
    if (!f || fread(magic,1,8,f)!=8 || memcmp(magic,"SHOFNT1",8)) {
        if (f) fclose(f); psp_unimplemented(psp_trace_last(),"font atlas absent or invalid"); return;
    }
    for (int i=0;i<FONT_COUNT;++i) {
        unsigned char n[4];
        if (fread(faces[i].info,1,264,f)!=264 || fread(n,1,4,f)!=4) goto corrupt;
        faces[i].count=le32(n);
        if (faces[i].count>65536) goto corrupt;
        faces[i].chars=calloc(faces[i].count,sizeof(glyph));
        if (!faces[i].chars) goto corrupt;
        for(uint32_t j=0;j<faces[i].count;++j) {
            glyph *g=faces[i].chars+j;
            if (fread(n,1,4,f)!=4) goto corrupt; g->code=le32(n);
            if (fread(g->info,1,60,f)!=60 || fread(n,1,4,f)!=4) goto corrupt;
            g->size=le32(n);
            if (g->size>16129 || g->size!=(uint64_t)le32(g->info)*le32(g->info+4)) goto corrupt;
            g->pixels=malloc(g->size?g->size:1);
            if (!g->pixels || fread(g->pixels,1,g->size,f)!=g->size) goto corrupt;
        }
    }
    fclose(f); atlas_loaded=1;
    fprintf(stderr,"FONT loaded 16 replacement Latin PGF faces\n"); return;
corrupt:
    fclose(f); psp_unimplemented(psp_trace_last(),"corrupt font atlas");
}
static uint32_t callback(uint32_t address,uint32_t user,uint32_t arg) {
    psp_cpu_state saved=psp_cpu;
    psp_cpu.r[PSP_REG_A0]=user; psp_cpu.r[PSP_REG_A1]=arg;
    psp_cpu.r[PSP_REG_RA]=0xFFFFFFFCu;
    psp_dispatch(address); uint32_t result=psp_cpu.r[PSP_REG_V0]; psp_cpu=saved; return result;
}
static int lib_index(uint32_t id) {
    for(int i=0;i<MAX_LIBS;++i) if(libs[i].id && libs[i].id==id) return i;
    return -1;
}
static font_handle *get_font(uint32_t id) {
    for(int i=0;i<MAX_OPEN;++i) if(handles[i].id && handles[i].id==id) return handles+i;
    return NULL;
}
static glyph *get_glyph(face *f,uint32_t code) {
    for(uint32_t j=0;j<f->count;++j) if(f->chars[j].code==code) return f->chars+j;
    if(code>=32 && code!=63) return get_glyph(f,63);
    return NULL;
}
static void new_lib(void) {
    load_atlas(); uint32_t p=psp_arg(0),error=psp_arg(1);
    if(!psp_mem_ptr(p,44) || !psp_mem_ptr(error,4)) { psp_ret(0x800200D3u); return; }
    for(int i=0;i<MAX_LIBS;++i) if(!libs[i].id) {
        library l={0,psp_read32(p),psp_read32(p+12),psp_read32(p+16)};
        if(!psp_lookup(l.alloc) || !psp_lookup(l.free)) { psp_write32(error,0x80460002u); psp_ret(0); return; }
        uint32_t num=psp_read32(p+4); if(num>9) num=9;
        l.id=callback(l.alloc,l.user,0x4C+num*(0x4C+0x230)+FONT_COUNT*0xA8);
        psp_write32(error,l.id?0:0x80460001u); libs[i]=l; psp_ret(l.id);
        fprintf(stderr,"FONT library=%08X user=%08X alloc=%08X fonts=%u\n",l.id,l.user,l.alloc,num); return;
    }
    psp_write32(error,0x80460001u); psp_ret(0);
}
static void optimum_font(void) {
    uint32_t lib=psp_arg(0),s=psp_arg(1),error=psp_arg(2);
    if(lib_index(lib)<0 || !psp_mem_ptr(s,168) || !psp_mem_ptr(error,4)) { psp_ret(0x80460002u); return; }
    float h=psp_read_f32(s),v=psp_read_f32(s+4);
    uint32_t family=psp_read16(s+20),style=psp_read16(s+22),language=psp_read16(s+26);
    fprintf(stderr,"FONT request h=%.3f v=%.3f family=%u style=%u language=%u\n",h,v,family,style,language);
    if(language && language!=2) { psp_unimplemented(psp_trace_last(),"non-Latin system font"); return; }
    int best=-1; float distance=1e30f;
    for(int i=0;i<FONT_COUNT;++i) {
        const unsigned char *f=faces[i].info+92;
        if((family && family!=le16(f+20)) || (style && style!=le16(f+22))) continue;
        float delta=(h?h-f32(f):0)*(h?h-f32(f):0)+(v?v-f32(f+4):0)*(v?v-f32(f+4):0);
        if(delta<distance) { best=i; distance=delta; }
    }
    psp_write32(error,0); psp_ret((uint32_t)best);
}
static void open_font(void) {
    int lib=lib_index(psp_arg(0)); uint32_t index=psp_arg(1),error=psp_arg(3);
    if(!psp_mem_ptr(error,4)) { psp_ret(0x80460002u); return; }
    if(lib<0 || index>=FONT_COUNT) { psp_write32(error,0x80460002u); psp_ret(0); return; }
    for(int i=0;i<MAX_OPEN;++i) if(!handles[i].id) {
        uint32_t id=callback(libs[lib].alloc,libs[lib].user,0x230);
        if(!id) { psp_write32(error,0x80460001u); psp_ret(0); return; }
        handles[i]=(font_handle){id,(int)index,lib}; psp_write32(error,0); psp_ret(id);
        fprintf(stderr,"FONT open index=%u handle=%08X\n",index,id); return;
    }
    psp_write32(error,0x80460001u); psp_ret(0);
}
static void font_info(void) {
    font_handle *h=get_font(psp_arg(0));
    if(!h || psp_mem_write_block(psp_arg(1),faces[h->face_index].info,264)) { psp_ret(0x80460002u); return; }
    psp_ret(0);
}
static void char_info(void) {
    font_handle *h=get_font(psp_arg(0)); uint32_t out=psp_arg(2); unsigned char zero[60]={0};
    if(!h || !psp_mem_ptr(out,60)) { psp_ret(0x80460002u); return; }
    glyph *g=get_glyph(faces+h->face_index,psp_arg(1)&0xFFFF);
    psp_mem_write_block(out,g?g->info:zero,60); psp_ret(0);
}
static int sample(glyph *g,int x,int y) {
    int w=(int)le32(g->info),h=(int)le32(g->info+4);
    return x<0 || y<0 || x>=w || y>=h ? 0 : g->pixels[y*w+x];
}
static void glyph_image(void) {
    font_handle *h=get_font(psp_arg(0)); uint32_t desc=psp_arg(2);
    if(!h || !psp_mem_ptr(desc,24)) { psp_ret(0x80460002u); return; }
    glyph *g=get_glyph(faces+h->face_index,psp_arg(1)&0xFFFF);
    if(!g) { psp_ret(0); return; }
    uint32_t format=psp_read32(desc),base=psp_read32(desc+20);
    int x=(int32_t)psp_read32(desc+4)>>6,y=(int32_t)psp_read32(desc+8)>>6;
    int frac=psp_read32(desc+4)&63,bw=psp_read16(desc+12),bh=psp_read16(desc+14),pitch=psp_read16(desc+16);
    if(format!=0 && format!=2) { psp_ret(0); return; }
    int w=(int)le32(g->info),height=(int)le32(g->info+4);
    uint64_t extent=(uint64_t)(bh?bh-1:0)*pitch+(format==0?(bw+1)/2:bw);
    if(extent>UINT32_MAX || !psp_mem_ptr(base,(uint32_t)extent)) { psp_ret(0x80460002u); return; }
    for(int j=0;j<height;++j) for(int i=0;i<w+(frac!=0);++i) {
        int dx=x+i,dy=y+j;
        if(dx<0 || dy<0 || dx>=bw || dy>=bh) continue;
        int scale=format==0?1:17;
        int value=sample(g,i-1,j)*scale*frac/64+(sample(g,i,j)*scale*(64-frac)+63)/64;
        uint32_t at=base+(uint32_t)(dy*pitch+(format==0?dx/2:dx));
        uint8_t old=psp_read8(at);
        if(format==0) {
            /* Natural order: even pixel in the low nibble. */
            int shift=(dx&1)?4:0, sum=((old>>shift)&15)+value;
            if(sum>15) sum=15;
            psp_write8(at,(uint8_t)((old&~(15<<shift))|(sum<<shift)));
        } else { int sum=old+value; psp_write8(at,(uint8_t)(sum>255?255:sum)); }
    }
    psp_ret(0);
}
#ifdef __vita__
/* vrw259 (B43): on the Vita the game's sceLibFont calls go to the Vita's own copy of the
 * PSP font library (ScePgf, the same API and the same structure layouts: 0x2C / 0x18 / 0xA8 / 0x3C / 0x108),
 * which opens the console's own PSP fonts (sa0:data/font/pgf/ltn0..15.pgf: FTT-NewRodin / FTT-Matisse, the
 * fonts a PSP has in flash0). The game asks for serif, bold, Latin at 7 pt (0892CA90): Matisse Bold, as on a
 * PSP (Adrenaline, a PSP video). The atlas of PPSSPP's replacement fonts (above) is the desktop's only.
 * Guest handles stay the game's own allocations (as before), each mapped to the Vita's handle. */
#include <psp2/pgf.h>
#include <psp2/sysmodule.h>
static SceFontLibHandle vlib[MAX_LIBS];
static SceFontHandle vfont[MAX_OPEN];
static void *v_alloc(void *user, unsigned int size) { (void)user; return malloc(size ? size : 1); }
static void v_free(void *user, void *p) { (void)user; free(p); }
static void v_new_lib(void) {
    uint32_t p=psp_arg(0),error=psp_arg(1);
    if(!psp_mem_ptr(p,44) || !psp_mem_ptr(error,4)) { psp_ret(0x800200D3u); return; }
    static int loaded; if(!loaded) { loaded=1; int rc=sceSysmoduleLoadModule(SCE_SYSMODULE_PGF); fprintf(stderr,"FONT vita pgf module=%d\n",rc); }
    for(int i=0;i<MAX_LIBS;++i) if(!libs[i].id) {
        library l={0,psp_read32(p),psp_read32(p+12),psp_read32(p+16)};
        if(!psp_lookup(l.alloc) || !psp_lookup(l.free)) { psp_write32(error,0x80460002u); psp_ret(0); return; }
        uint32_t num=psp_read32(p+4); if(num>9) num=9;
        SceFontNewLibParams vp; memset(&vp,0,sizeof vp);
        vp.numFonts=num?num:1; vp.allocFunc=v_alloc; vp.freeFunc=v_free;
        unsigned int verr=0; SceFontLibHandle h=sceFontNewLib(&vp,&verr);
        if(!h) { psp_write32(error,verr?verr:0x80460001u); psp_ret(0); fprintf(stderr,"FONT vita new_lib failed err=%08X\n",verr); return; }
        l.id=callback(l.alloc,l.user,0x4C+num*(0x4C+0x230)+FONT_COUNT*0xA8);   /* the game's own allocation, the guest handle */
        if(!l.id) { sceFontDoneLib(h); psp_write32(error,0x80460001u); psp_ret(0); return; }
        libs[i]=l; vlib[i]=h; psp_write32(error,0); psp_ret(l.id);
        fprintf(stderr,"FONT vita library=%08X fonts=%u fontlist=%d\n",l.id,num,sceFontGetNumFontList(h,&verr)); return;
    }
    psp_write32(error,0x80460001u); psp_ret(0);
}
static void v_optimum_font(void) {
    int lib=lib_index(psp_arg(0)); uint32_t s=psp_arg(1),error=psp_arg(2);
    if(lib<0 || !psp_mem_ptr(s,168) || !psp_mem_ptr(error,4)) { psp_ret(0x80460002u); return; }
    SceFontStyle st; psp_mem_read_block(&st,s,sizeof st);
    unsigned int verr=0; int index=sceFontFindOptimumFont(vlib[lib],&st,&verr);
    fprintf(stderr,"FONT vita request h=%.3f family=%u style=%u language=%u -> index=%d err=%08X\n",
            (double)st.fontH,st.fontFamily,st.fontStyle,st.fontLanguage,index,verr);
    psp_write32(error,verr); psp_ret((uint32_t)index);
}
static void v_open_font(void) {
    int lib=lib_index(psp_arg(0)); uint32_t index=psp_arg(1),mode=psp_arg(2),error=psp_arg(3);
    if(!psp_mem_ptr(error,4)) { psp_ret(0x80460002u); return; }
    if(lib<0) { psp_write32(error,0x80460002u); psp_ret(0); return; }
    for(int i=0;i<MAX_OPEN;++i) if(!handles[i].id) {
        unsigned int verr=0; SceFontHandle h=sceFontOpen(vlib[lib],index,mode,&verr);
        if(!h) { psp_write32(error,verr?verr:0x80460002u); psp_ret(0); fprintf(stderr,"FONT vita open index=%u failed err=%08X\n",index,verr); return; }
        uint32_t id=callback(libs[lib].alloc,libs[lib].user,0x230);   /* the game's own allocation, the guest handle */
        if(!id) { sceFontClose(h); psp_write32(error,0x80460001u); psp_ret(0); return; }
        handles[i]=(font_handle){id,(int)index,lib}; vfont[i]=h; psp_write32(error,0); psp_ret(id);
        SceFontInfo fi; if(!sceFontGetFontInfo(h,&fi)) fprintf(stderr,"FONT vita open index=%u handle=%08X name=%.64s style=%.64s\n",index,id,fi.fontStyle.fontName,fi.fontStyle.fontFileName);
        return;
    }
    psp_write32(error,0x80460001u); psp_ret(0);
}
static SceFontHandle v_font(uint32_t id) { for(int i=0;i<MAX_OPEN;++i) if(handles[i].id && handles[i].id==id) return vfont[i]; return NULL; }
static void v_font_info(void) {
    SceFontHandle h=v_font(psp_arg(0)); SceFontInfo fi;
    if(!h || !psp_mem_ptr(psp_arg(1),sizeof fi)) { psp_ret(0x80460002u); return; }
    int rc=sceFontGetFontInfo(h,&fi); if(!rc) psp_mem_write_block(psp_arg(1),&fi,sizeof fi); psp_ret((uint32_t)rc);
}
static void v_char_info(void) {
    SceFontHandle h=v_font(psp_arg(0)); uint32_t out=psp_arg(2); SceFontCharInfo ci;
    if(!h || !psp_mem_ptr(out,sizeof ci)) { psp_ret(0x80460002u); return; }
    memset(&ci,0,sizeof ci); int rc=sceFontGetCharInfo(h,psp_arg(1),&ci);
    psp_mem_write_block(out,&ci,sizeof ci); psp_ret((uint32_t)rc);
}
static void v_glyph_image(void) {
    SceFontHandle h=v_font(psp_arg(0)); uint32_t desc=psp_arg(2); SceFontGlyphImage gi;
    if(!h || !psp_mem_ptr(desc,sizeof gi)) { psp_ret(0x80460002u); return; }
    psp_mem_read_block(&gi,desc,sizeof gi);
    const uint32_t base=gi.bufferPtr;
    const uint64_t bpp2=gi.pixelFormat==0u?1u:gi.pixelFormat==1u?1u:gi.pixelFormat==2u?2u:gi.pixelFormat==3u?6u:8u;   /* 4, 4, 8, 24, 32 bits: twice the bytes */
    const uint64_t extent=(uint64_t)gi.bytesPerLine*(gi.bufHeight?gi.bufHeight:1u)+((uint64_t)gi.bufWidth*bpp2+1u)/2u;
    void *dst=extent<=0x01000000u?psp_mem_ptr(base,(uint32_t)extent):NULL;
    if(!dst) { psp_ret(0x80460002u); return; }
    gi.bufferPtr=(unsigned int)(uintptr_t)dst;
    int rc=sceFontGetCharGlyphImage(h,psp_arg(1),&gi);
    psp_mem_mark_write(base,(uint32_t)extent);   /* the glyph cache texture (mem.h: raw writes are marked) */
    psp_ret((uint32_t)rc);
}
#endif
void origins_font_register(void) {
#ifdef __vita__
    psp_hle_register(0x67F17ED7,"sceLibFont","sceFontNewLib",v_new_lib);
    psp_hle_register(0x099EF33C,"sceLibFont","sceFontFindOptimumFont",v_optimum_font);
    psp_hle_register(0xA834319D,"sceLibFont","sceFontOpen",v_open_font);
    psp_hle_register(0x0DA7535E,"sceLibFont","sceFontGetFontInfo",v_font_info);
    psp_hle_register(0xDCC80C2F,"sceLibFont","sceFontGetCharInfo",v_char_info);
    psp_hle_register(0x980F4895,"sceLibFont","sceFontGetCharGlyphImage",v_glyph_image);
    return;
#endif
    psp_hle_register(0x67F17ED7,"sceLibFont","sceFontNewLib",new_lib);
    psp_hle_register(0x099EF33C,"sceLibFont","sceFontFindOptimumFont",optimum_font);
    psp_hle_register(0xA834319D,"sceLibFont","sceFontOpen",open_font);
    psp_hle_register(0x0DA7535E,"sceLibFont","sceFontGetFontInfo",font_info);
    psp_hle_register(0xDCC80C2F,"sceLibFont","sceFontGetCharInfo",char_info);
    psp_hle_register(0x980F4895,"sceLibFont","sceFontGetCharGlyphImage",glyph_image);
}
