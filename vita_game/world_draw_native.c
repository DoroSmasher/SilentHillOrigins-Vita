/* Fable s3b (2026-11-02): static world atomics drawn by the Vita (game side).
 *
 * Import, once per RenderWare resource (geometry instance): every mesh's
 * vertices into the subsystem's vertex format (wd_vertex: float position,
 * ABGR colour, float uv) and u16 indices, in GPU-mapped memory; every
 * texture once as an 8-bit palette texture (P4 widened to P8) with its 8888
 * palette, unswizzled. Draw: in the main scene pass only (world_scene's
 * group draw sets sho_world_draw_pass for the three main-scene call sites),
 * for an unlit, non-skinned atomic whose meshes and textures import, the
 * static model renderer (static_model_native.c) calls sho_world_draw_static
 * after the game has uploaded the model matrix; it emits one NGU_REC_NATIVE
 * marker and returns 1, and the old mesh loop (rw189 0896BCC8, the material
 * and texture state, sceGuDrawArray -> ngu_draw_array) does not run for it.
 *
 * Boundary that stays (transitional): the atomic's render callback chain up
 * to the static model renderer (instance check, the light gathering 0896E3E0
 * which here only selects "unlit", the matrix push and upload), and the
 * raster LRU 088DE724 once per texture import.
 *
 * Runtime A/B: ux0:data/sho_native/world_draw.txt containing 0 = old path. */
#include "a2_host.h"
#include "world_draw.h"
#include "claude_pool.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#include <psp2/gxm.h>
#endif

#define WD_FLAGS 0x08CF8298u        /* the pass flags the object renderers read */
#define WD_LIT 0x08D8B4C0u          /* nonzero: the atomic is lit (0896E3E0) */
#define WD_RASTER_PLUGIN 0x08D8CBC0u
#define WD_RASTER_LRU 0x088DE724u
extern int sho_world_draw_pass;     /* world_scene_native.c */
extern uint64_t ngu_stats[12];
void ngu_clut_mode_now(int *fmt,int *shift,int *mask,int *start);

static int wd_on=-1;
static struct {uint64_t calls,converted,meshes,ngu_draws_inside,imports,texture_imports,bytes,
 not_pass,lit,skinned_or_sector,unsupported,pool_full,reimports,us;} wd_st;
static uint64_t wd_last;

static int wd_enabled(void){
 if(wd_on<0){
  wd_on=0;   /* fab47g: off by default (GPU hang in Dahlia's house, nothing converted in town); world_draw.txt "1" turns it on */
#ifdef __vita__
  FILE *f=fopen("ux0:data/sho_native/world_draw.txt","r");
  if(f){int v;if(fscanf(f,"%d",&v)==1)wd_on=v!=0;fclose(f);}
#endif
  fprintf(stderr,"PERF WORLD_DRAW_INIT on=%d\n",wd_on);
 }
 return wd_on;
}

/* ---- GPU-mapped pool (bump allocation; resident until the process ends) -- */
#define WD_POOL (24u<<20)
static uint8_t *wd_pool;static uint32_t wd_used,wd_size;static int wd_pool_failed;
static void *wd_alloc(uint32_t bytes,uint32_t align){
 if(!wd_pool&&!wd_pool_failed){
#ifdef __vita__
  for(uint32_t size=WD_POOL;size>=(8u<<20)&&!wd_pool;size>>=1){
   const SceUID b=sceKernelAllocMemBlock("sho_world_draw",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,size,NULL);
   if(b<0)continue;
   void *p=NULL;if(sceKernelGetMemBlockBase(b,&p)<0||sceGxmMapMemory(p,size,SCE_GXM_MEMORY_ATTRIB_READ)<0){sceKernelFreeMemBlock(b);continue;}
   wd_pool=p;wd_size=size;
  }
#else
  wd_pool=malloc(WD_POOL);wd_size=wd_pool?WD_POOL:0;
#endif
  if(!wd_pool)wd_pool_failed=1;
  fprintf(stderr,"PERF WORLD_DRAW_POOL bytes=%u ok=%d\n",wd_size,wd_pool!=NULL);
 }
 if(!wd_pool)return NULL;
 const uint32_t at=(wd_used+align-1u)&~(align-1u);
 if(at+bytes>wd_size){wd_st.pool_full++;return NULL;}
 wd_used=at+bytes;wd_st.bytes+=bytes;return wd_pool+at;
}

/* ---- small maps ----------------------------------------------------------- */
typedef struct {uint32_t key;void *value;} wd_slot;
static wd_slot *wd_models,*wd_textures;static unsigned wd_model_cap,wd_texture_cap;
static void **wd_find(wd_slot **t,unsigned *cap,uint32_t key,int create){
 if(!*t){*cap=4096;*t=calloc(*cap,sizeof **t);if(!*t)return NULL;}
 unsigned i=(key*2654435761u>>12)&(*cap-1u);
 for(unsigned n=0;n<*cap;n++,i=(i+1u)&(*cap-1u)){
  if((*t)[i].key==key)return &(*t)[i].value;
  if(!(*t)[i].key){if(!create)return NULL;(*t)[i].key=key;return &(*t)[i].value;}
 }
 return NULL;   /* full: no new entries */
}

/* ---- vertices ----------------------------------------------------------- */
/* The PSP vertex layout: weights, uv, colour, normal, position, each aligned
 * to its element size (the same rule ngx_layout states). */
typedef struct {unsigned stride;int off_t,off_c,off_p;} wd_layout;
static const unsigned wd_esz[4]={0,1,2,4},wd_csz[8]={0,0,0,0,2,2,2,4};
static unsigned wd_align(unsigned v,unsigned a){return a?(v+a-1u)/a*a:v;}
static void wd_layout_of(uint32_t vt,wd_layout *l){
 const unsigned tc=vt&3u,col=vt>>2&7u,nrm=vt>>5&3u,pos=vt>>7&3u,wt=vt>>9&3u,wc=(vt>>14&7u)+1u;
 unsigned o=0,al=1;l->off_t=l->off_c=l->off_p=-1;
 if(wt){const unsigned s=wd_esz[wt];o=wd_align(o,s);o+=s*wc;if(s>al)al=s;}
 if(tc){const unsigned s=wd_esz[tc];o=wd_align(o,s);l->off_t=(int)o;o+=s*2u;if(s>al)al=s;}
 if(col){const unsigned s=wd_csz[col];o=wd_align(o,s);l->off_c=(int)o;o+=s;if(s>al)al=s;}
 if(nrm){const unsigned s=wd_esz[nrm];o=wd_align(o,s);o+=s*3u;if(s>al)al=s;}
 if(pos){const unsigned s=wd_esz[pos];o=wd_align(o,s);l->off_p=(int)o;o+=s*3u;if(s>al)al=s;}
 l->stride=wd_align(o,al);
}
static float wd_comp(const uint8_t *p,unsigned k,int sgn){
 if(k==3){float v;memcpy(&v,p,4);return v;}
 if(k==2){uint16_t v;memcpy(&v,p,2);return sgn?(float)(int16_t)v:(float)v;}
 return sgn?(float)(int8_t)*p:(float)*p;
}
/* one vertex in the subsystem's format: position and uv scaled as the GE
 * reads them (8-bit /128, 16-bit /32768, float as is), colour 8888 as is */
void wd_decode_vertex(uint32_t vt,const wd_layout *l,const uint8_t *src,wd_vertex *out){
 static const float sc[4]={1.0f,1.0f/128.0f,1.0f/32768.0f,1.0f};
 const unsigned tc=vt&3u,col=vt>>2&7u,pos=vt>>7&3u;
 for(unsigned k=0;k<3;k++)out->pos[k]=wd_comp(src+l->off_p+k*wd_esz[pos],pos,1)*sc[pos];
 if(tc)for(unsigned k=0;k<2;k++)out->uv[k]=wd_comp(src+l->off_t+k*wd_esz[tc],tc,0)*sc[tc];
 else out->uv[0]=out->uv[1]=0;
 if(col==7)memcpy(&out->colour,src+l->off_c,4);else out->colour=0xFFFFFFFFu;
}
static int wd_vtype_ok(uint32_t vt){
 const unsigned col=vt>>2&7u,pos=vt>>7&3u,wt=vt>>9&3u,morph=vt>>18&7u,through=vt>>23&1u;
 return pos&&!wt&&!morph&&!through&&(col==0||col==7);
}

/* ---- textures ----------------------------------------------------------- */
/* Texel x,y of a 4- or 8-bit PSP texture: its palette index. Swizzled
 * textures are 16-byte x 8-row blocks, row-major over the buffer width. */
unsigned wd_texel_index(const uint8_t *data,unsigned bits,unsigned bw,int swizzled,unsigned x,unsigned y){
 const unsigned row=bw*bits/8u,bx=x*bits/8u;
 size_t off;
 if(swizzled){const unsigned blocks=row/16u;off=((size_t)((y/8u)*blocks+bx/16u)*8u+(y&7u))*16u+(bx&15u);}
 else off=(size_t)y*row+bx;
 const unsigned b=data[off];
 return bits==8?b:(x&1u)?b>>4:b&15u;
}
/* the raster's level 0: size, buffer width, address, format, swizzle, CLUT */
typedef struct {unsigned w,h,bw,fmt,swizzled,entries;uint32_t tbp,clut;} wd_raster;
static int wd_raster_read(uint32_t raster,wd_raster *o){
 const uint32_t plugin=raster+a2_word(WD_RASTER_PLUGIN),s1=(a2_word(raster+32)>>24&0xFFu)<<8;
 const uint32_t size=a2_word(plugin);
 o->w=size&0x3FFu;o->h=size>>10&0x3FFu;o->bw=size>>20&0x3FFu;o->tbp=a2_word(plugin+4);
 o->fmt=a2_word(plugin+80)&0xFu;o->swizzled=a2_word(plugin+84)&1u;
 const uint32_t clut=s1&0x6000u;o->entries=clut==0x2000u?256u:clut==0x4000u?16u:0u;o->clut=a2_word(raster+8);
 return o->w&&o->h&&o->w<=1024u&&o->h<=1024u&&!(o->w&(o->w-1u))&&!(o->h&(o->h-1u))&&o->bw>=o->w&&
  (o->fmt==4u||o->fmt==5u)&&o->entries&&(o->fmt==5u?o->entries==256u:1)&&o->tbp&&o->clut;
}
static const void *wd_texture(uint32_t raster){
 void **slot=wd_find(&wd_textures,&wd_texture_cap,raster,1);
 if(!slot)return NULL;
 if(*slot)return *slot;
 int cf,cs,cm,cst;ngu_clut_mode_now(&cf,&cs,&cm,&cst);
 if(cf!=3||cs!=0||cm!=0xFF||cst!=0)return NULL;   /* other palette modes: old path */
 { const uint32_t a[1]={raster};a2_engine(WD_RASTER_LRU,a,1); }   /* the game's raster LRU, as before a texture bind */
 wd_raster t;if(!wd_raster_read(raster,&t))return NULL;
 const unsigned bits=t.fmt==4u?4u:8u,row=t.bw*bits/8u,stride=wd_align(t.w,16u);
 const uint8_t *src=psp_mem_ptr(t.tbp&PSP_ADDR_MASK,row*wd_align(t.h,8u));
 const uint32_t *pal=psp_mem_ptr(t.clut&PSP_ADDR_MASK,t.entries*4u);
 if(!src||!pal)return NULL;
 uint32_t *palette=wd_alloc(256u*4u,64u);uint8_t *texels=palette?wd_alloc(stride*t.h,16u):NULL;
 if(!palette||!texels)return NULL;
 memset(palette,0,256u*4u);memcpy(palette,pal,t.entries*4u);
 for(unsigned y=0;y<t.h;y++)for(unsigned x=0;x<t.w;x++)texels[(size_t)y*stride+x]=(uint8_t)wd_texel_index(src,bits,t.bw,t.swizzled,x,y);
#ifdef __vita__
 SceGxmTexture *g=malloc(sizeof *g);
 if(!g||sceGxmTextureInitLinearStrided(g,texels,SCE_GXM_TEXTURE_FORMAT_P8_ABGR,t.w,t.h,stride)<0||sceGxmTextureSetPalette(g,palette)<0){free(g);return NULL;}
#else
 void *g=texels;
#endif
 wd_st.texture_imports++;
 return *slot=g;
}

/* ---- models ------------------------------------------------------------- */
typedef struct {wd_model m;unsigned count;int ok;uint32_t key[WD_MESHES][7];} wd_entry;   /* key: material raster vaddr iaddr vtype count prim */
static void wd_mesh_key(uint32_t mesh,uint32_t *k){
 const uint32_t mat=a2_word(mesh+4),tex=mat?a2_word(mat):0;
 k[0]=mat;k[1]=tex?a2_word(tex):0;k[2]=a2_word(mesh+28);k[3]=a2_word(mesh+24);k[4]=a2_word(mesh+16);k[5]=a2_word(mesh+20);k[6]=a2_word(mesh+12);
}
static int wd_import_mesh(uint32_t mesh,wd_mesh *o){
 uint32_t k[7];wd_mesh_key(mesh,k);
 const uint32_t mat=k[0],raster=k[1],vaddr=k[2],iaddr=k[3],vt=k[4],count=k[5],prim=k[6];
 if(!mat||(a2_word(mat+4)>>24)!=0xFFu)return 0;            /* blended materials stay on the old path */
 if((prim!=3u&&prim!=4u&&prim!=5u)||!count||count>65535u||!wd_vtype_ok(vt)||!vaddr)return 0;
 const unsigned idx=vt>>11&3u;if(idx==3u)return 0;
 if(idx&&!iaddr)return 0;
 if(a2_word(mat)&&!raster)return 0;
 const void *texture=NULL;
 if(raster&&!(texture=wd_texture(raster)))return 0;
 uint16_t *ind=wd_alloc(count*2u,16u);if(!ind)return 0;
 unsigned nverts=count;
 if(idx){
  const uint8_t *ip=psp_mem_ptr(iaddr&PSP_ADDR_MASK,count*(idx==1u?1u:2u));if(!ip)return 0;
  unsigned mx=0;
  for(unsigned i=0;i<count;i++){uint16_t v;if(idx==1u)v=ip[i];else memcpy(&v,ip+2u*i,2);ind[i]=v;if(v>mx)mx=v;}
  nverts=mx+1u;
 }else for(unsigned i=0;i<count;i++)ind[i]=(uint16_t)i;
 wd_layout l;wd_layout_of(vt,&l);
 const uint8_t *vp=psp_mem_ptr(vaddr&PSP_ADDR_MASK,nverts*l.stride);if(!vp)return 0;
 wd_vertex *vs=wd_alloc(nverts*sizeof *vs,16u);if(!vs)return 0;
 for(unsigned i=0;i<nverts;i++)wd_decode_vertex(vt,&l,vp+(size_t)i*l.stride,&vs[i]);
 *o=(wd_mesh){vs,ind,count,nverts,prim,texture,a2_word(mat+80),(vt>>2&7u)==7u};
 return 1;
}
static const wd_entry *wd_model_for(uint32_t resource,unsigned count){
 void **slot=wd_find(&wd_models,&wd_model_cap,resource,1);
 if(!slot)return NULL;
 wd_entry *e=*slot;
 if(e){
  int same=e->count==count;
  for(unsigned i=0;same&&i<count;i++){uint32_t k[7];wd_mesh_key(resource+32u+i*32u,k);same=!memcmp(k,e->key[i],sizeof k);}
  if(same)return e->ok?e:NULL;   /* a refusal is remembered under the same key */
  wd_st.reimports++;
 }else{e=calloc(1,sizeof *e);if(!e)return NULL;*slot=e;}
 memset(e,0,sizeof *e);e->m.resource=resource;e->count=count;
 for(unsigned i=0;i<count;i++)wd_mesh_key(resource+32u+i*32u,e->key[i]);
 for(unsigned i=0;i<count;i++)if(!wd_import_mesh(resource+32u+i*32u,&e->m.mesh[i]))return NULL;
 e->m.mesh_count=count;e->ok=1;wd_st.imports++;
 return e;
}

static void wd_report(void){
 const uint64_t now=sho_pool_us();
 if(!wd_last){wd_last=now;return;}
 if(now-wd_last<10000000u)return;
 fprintf(stderr,"PERF WORLD_DRAW on=%d s=%.1f calls=%llu converted=%llu meshes=%llu ngu_draws_in_converted=%llu not_main_pass=%llu lit=%llu skinned_or_sector=%llu unsupported=%llu imports=%llu reimports=%llu textures=%llu pool_kb=%llu pool_full=%llu native_ms=%.2f\n",
  wd_on,(double)(now-wd_last)/1e6,(unsigned long long)wd_st.calls,(unsigned long long)wd_st.converted,(unsigned long long)wd_st.meshes,
  (unsigned long long)wd_st.ngu_draws_inside,(unsigned long long)wd_st.not_pass,(unsigned long long)wd_st.lit,(unsigned long long)wd_st.skinned_or_sector,
  (unsigned long long)wd_st.unsupported,(unsigned long long)wd_st.imports,(unsigned long long)wd_st.reimports,(unsigned long long)wd_st.texture_imports,
  (unsigned long long)(wd_used>>10),(unsigned long long)wd_st.pool_full,(double)wd_st.us/1000.0);
 const uint64_t imports=wd_st.imports,textures=wd_st.texture_imports,bytes=wd_st.bytes;
 memset(&wd_st,0,sizeof wd_st);wd_st.imports=imports;wd_st.texture_imports=textures;wd_st.bytes=bytes;wd_last=now;
}

/* static_model_native.c, after the model matrix upload: 1 when the object
 * was handed to the Vita renderer (the caller skips the old mesh loop). */
int sho_world_draw_static(uint32_t resource,uint32_t object,uint32_t object_type,uint32_t geometry_flags){
 wd_st.calls++;wd_report();
 if(!wd_enabled())return 0;
 if(!sho_world_draw_pass){wd_st.not_pass++;return 0;}
 if(object_type!=1u){wd_st.skinned_or_sector++;return 0;}
 if(a2_word(WD_LIT)){wd_st.lit++;return 0;}
 if(a2_word(WD_FLAGS)&0x396u){wd_st.unsupported++;return 0;}   /* no-material, alternate texture, record-only, replay, sector passes */
 const uint64_t t0=sho_pool_us();
 const unsigned count=*(uint16_t*)a2_span(resource+30u,2);
 if(!count||count>WD_MESHES||a2_word(resource+32u)){wd_st.unsupported++;return 0;}   /* prebuilt GE call lists: old path */
 const wd_entry *e=wd_model_for(resource,count);
 if(!e){wd_st.unsupported++;wd_st.us+=sho_pool_us()-t0;return 0;}
 wd_draw d;memset(&d,0,sizeof d);
 d.model=&e->m;d.prelit=(geometry_flags&8u)!=0;
 for(unsigned i=0;i<count;i++){
  const uint32_t mat=a2_word(resource+32u+i*32u+4u),rgba=a2_word(mat+4);
  if((rgba>>24)!=0xFFu){wd_st.unsupported++;return 0;}   /* faded this frame: old path */
  d.material[i]=rgba;
 }
 const uint64_t before=ngu_stats[0];
 if(!ngu_native_world(&d,e->key[0][2])){wd_st.unsupported++;return 0;}
 wd_st.ngu_draws_inside+=ngu_stats[0]-before;
 wd_st.converted++;wd_st.meshes+=count;wd_st.us+=sho_pool_us()-t0;
 (void)object;
 return 1;
}
