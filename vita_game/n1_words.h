/* Claude N1 (D14): the GE words of the RW static-mesh path, computed natively
 * from the game's RW objects. Bit layouts come from the generated bodies of
 * 089671D0, 089675C0, 08967398 (+08982D04/DA0/E48/E10), 08982CA8/CD4 and
 * 08982E6C (c296b lean-batch-031/033), cross-read with REA. All arithmetic is
 * uint32 with the guest's wraparound (F-1 at F=0, 31-clz(0)). R reads guest
 * RAM. No cursor, no list, no guest stack: callers own where words go. */
#ifndef SHO_N1_WORDS_H
#define SHO_N1_WORDS_H
#include <stdint.h>
#include <psprecomp/vfpu.h>
#define N1_CURSOR 0x08D8BA7Cu      /* GU list write pointer */
#define N1_LIGHTING 0x08D8B4C0u    /* 0: prelit material path of 089671D0 */
#define N1_PLUGIN 0x08D8CBC0u      /* raster plugin offset used by 08967398 */
typedef uint32_t (*n1_read_fn)(uint32_t);
static inline uint32_t n1_clz(uint32_t x){return x?(uint32_t)__builtin_clz(x):32u;}
/* 089671D0, prelit branch (lighting word zero): ten words. */
static inline unsigned n1_material_prelit(n1_read_fn R,uint32_t mat,uint32_t *w){
 const uint32_t c=R(mat+4);
 w[0]=(c&0xFFFFFFu)|0x5C000000u;
 w[1]=(c>>24)|0x5D000000u;
 w[2]=(R(0x089ECA58u)&0xFFFFFFu)|0x54000000u;
 w[3]=(R(0x089ECA60u)&0xFFFFFFu)|0x55000000u;
 w[4]=(R(0x089ECA5Cu)>>24)|0x58000000u;
 w[5]=0x17000001u;w[6]=0x18000000u;w[7]=0x19000000u;w[8]=0x1A000000u;w[9]=0x1B000000u;
 return 10;
}
/* 089671D0, lit branch (lighting word nonzero): three words. The products run
 * through the runtime's VFPU ops in the generated order, so their edge cases
 * and the scratch lanes V1/V2/V4 end exactly as the guest leaves them. The
 * inputs C000, S043 (scale) and S063 (1/255) are the caller's (0896BCC8). */
static inline unsigned n1_material_lit(n1_read_fn R,uint32_t mat,uint32_t flags,uint32_t *w){
 psp_lv_s(3,mat+12);psp_lv_s(35,mat+20);
 psp_vfpu_set_prefix(0,0x008040u);psp_vmul(1,3,0,4);
 psp_vfpu_set_prefix(0,0x008055u);psp_vunary(PSP_VU_MOV,2,3,4);
 if(flags&0x40u){
  const uint32_t c=R(mat+4);
  psp_mtv(4,c&0xFFu);psp_mtv(36,(c>>8)&0xFFu);psp_mtv(68,(c>>16)&0xFFu);psp_mtv(100,c>>24);
  psp_vi2f(4,4,0,4);psp_vscl(4,4,99,4);psp_vmul(1,4,1,4);psp_vmul(2,4,2,4);
 }
 psp_vscl(1,1,67,4);psp_vscl(2,2,67,4);
 psp_vf2i(1,1,1,23,4);psp_vf2i(2,2,1,23,4);
 psp_vi2x(4,1,0,4);psp_vi2x(36,2,0,4);
 const uint32_t a=psp_mfv(4),d=psp_mfv(36);
 w[0]=(a&0xFFFFFFu)|0x54000000u;w[1]=(d&0xFFFFFFu)|0x56000000u;w[2]=(a>>24)|0x5D000000u;
 return 3;
}
/* 08969D50, called at the end of the prelit branch: nine stores. */
static const uint32_t n1_reset_addr[9]={0x08D856B4u,0x08D856B8u,0x08D856C0u,0x08D856C4u,
 0x08D8B4C0u,0x08D8B4C8u,0x08D8B4D0u,0x08D8B4D8u,0x08D8B4E0u};
static const uint32_t n1_reset_value[9]={4,0,0,0,0,0,0,0,0};
/* 089675C0 as fields: filter is the low word the filter call gets, mag<<8|min
 * with the guest's wraparound (m=0: min is all ones). */
typedef struct {uint32_t wrap_u,wrap_v,filter,bits;} n1_sampler_state;
static inline __attribute__((always_inline)) void n1_sampler_fields(n1_read_fn R,uint32_t mat,n1_sampler_state *s){
 const uint32_t f=R(mat+80),u=(f&0xF00u)>>8,v=(f&0xF000u)>>12,m=f&0xFFu;
 const uint32_t cu=(((u>>1)&u&1u)|((u>>2)&1u)),cv=(((v>>1)&v&1u)|((v>>2)&1u));
 const uint32_t min=m<3u?m-1u:m+1u,mag=(~m)&1u;
 s->wrap_u=cu;s->wrap_v=cv;s->filter=(mag<<8)|min;
 s->bits=(u&7u)|(cu<<9)|((v&7u)<<3)|(cv<<12)|((m&7u)<<6)|((min&7u)<<15)|(mag<<18);
}
/* 089675C0: wrap (08982CA8) and filter (08982CD4) words, returns the bits. */
static inline uint32_t n1_sampler(n1_read_fn R,uint32_t mat,uint32_t *w){
 n1_sampler_state s;n1_sampler_fields(R,mat,&s);
 w[0]=0xC7000000u|((s.wrap_v&1u)<<8)|(s.wrap_u&1u);
 w[1]=0xC6000000u|s.filter;
 return s.bits;
}
/* 08982D04: TBP/TBW/TSIZE for one level. */
static inline void n1_level(uint32_t level,uint32_t size,uint32_t tbp,uint32_t *w){
 const uint32_t a1=size&0x3FFu,a2=(size>>10)&0x3FFu,a3=(size>>20)&0x3FFu;
 w[0]=((level+0xA0u)<<24)|(tbp&0xFFFFFFu);
 w[1]=((level+0xA8u)<<24)|(((tbp>>24)&0xFu)<<16)|a3;
 w[2]=((level+0xB8u)<<24)|((31u-n1_clz(a2))<<8)|(31u-n1_clz(a1));
}
/* 08967398 after its 088DE724 call, as fields: per level the size word and the
 * address; the CLUT when the raster has one; format and swizzle. */
#define N1_LEVELS 6u
typedef struct {
 unsigned levels,clut_on;
 uint32_t size[N1_LEVELS],tbp[N1_LEVELS],clut_addr,clut_blocks,format,swizzle;
} n1_raster_state;
static inline __attribute__((always_inline)) void n1_raster_fields(n1_read_fn R,uint32_t raster,n1_raster_state *s){
 const uint32_t s3=raster+R(N1_PLUGIN),s1=(R(raster+32)>>24&0xFFu)<<8;   /* byte at +35 */
 unsigned levels=1;
 if(s1&0x8000u){
  const uint32_t k=R(raster+12);
  levels=k==0x200u?6:k==0x100u?5:k==0x80u?4:k==0x40u?3:k==0x20u?2:1;
 }
 s->levels=levels;
 for(unsigned l=0;l<levels;l++){s->size[l]=R(s3+l*8);s->tbp[l]=R(s3+l*8+4);}
 const uint32_t clut=s1&0x6000u;
 s->clut_on=clut!=0;
 if(clut){
  const uint32_t a0=((uint32_t)((int32_t)clut>>13))&0xFFFFu;
  s->clut_blocks=(a0|((a0&1u)<<5))&0x22u;
  s->clut_addr=R(raster+8);
 }
 s->format=R(s3+80);s->swizzle=R(s3+84);
}
/* A level of zero width or height has no log2: the guest's 31-clz(0) wraps
 * over the command byte, its TSIZE word sets nothing. */
static inline int n1_raster_regular(const n1_raster_state *s){
 for(unsigned l=0;l<s->levels;l++)if(!(s->size[l]&0x3FFu)||!(s->size[l]>>10&0x3FFu))return 0;
 return 1;
}
/* The same as GE words: levels, optional CLUT, flush, mode. */
static inline unsigned n1_raster(n1_read_fn R,uint32_t raster,uint32_t *w){
 n1_raster_state s;n1_raster_fields(R,raster,&s);
 unsigned n=0;
 for(unsigned l=0;l<s.levels;l++){n1_level(l,s.size[l],s.tbp[l],w+n);n+=3;}
 if(s.clut_on){
  w[n++]=(s.clut_addr&0xFFFFFFu)|0xB0000000u;
  w[n++]=(((s.clut_addr>>24)&0xFu)<<16)|0xB1000000u;
  w[n++]=s.clut_blocks|0xC4000000u;
 }
 w[n++]=0xCB000000u;
 w[n++]=0xC2000000u|(((s.levels-1u)&7u)<<16)|(s.swizzle&1u);
 w[n++]=0xC3000000u|(s.format&0xFu);
 return n;
}
/* 08982E6C(a0 prim, a1 vtype, a2 count, a3 index address, t0 vertex address). */
static inline unsigned n1_draw(uint32_t prim,uint32_t vtype,uint32_t count,uint32_t iaddr,uint32_t vaddr,uint32_t *w){
 w[0]=0x12000000u|(vtype&0xFFFFFFu);
 w[1]=0x10000000u|(((vaddr>>24)&31u)<<16);
 w[2]=0x01000000u|(vaddr&0xFFFFFFu);
 w[3]=0x10000000u|(((iaddr>>24)&31u)<<16);
 w[4]=0x02000000u|(iaddr&0xFFFFFFu);
 w[5]=0x04000000u|((prim&7u)<<16)|(count&0xFFFFu);
 return 6;
}
#endif
