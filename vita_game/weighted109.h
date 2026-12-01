#ifndef SHO_WEIGHTED109_H
#define SHO_WEIGHTED109_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <limits.h>
#include <psprecomp/render.h>
/* Independent stream bases keep U16 indices local to a bank. Geometry storage
 * can grow without truncating the slot index or overwriting queued versions. */
#define SHO_W130_BANKS 2u
#define SHO_W130_SLOTS_PER_BANK 64u
#define SHO_W109_SLOTS (SHO_W130_BANKS*SHO_W130_SLOTS_PER_BANK)
#define SHO_W109_VERTICES 1024u
_Static_assert(SHO_W130_SLOTS_PER_BANK*SHO_W109_VERTICES<=65536u,"weighted U16 local bank bounds");
static unsigned sho_weighted_first130(unsigned slot){return (slot%SHO_W130_SLOTS_PER_BANK)*SHO_W109_VERTICES;}
static unsigned sho_weighted_base130(unsigned slot){return (slot/SHO_W130_SLOTS_PER_BANK)*SHO_W130_SLOTS_PER_BANK*SHO_W109_VERTICES;}
/* Matches decoded float52, then eight independent weights. No normalized sum:
 * PSP skinning uses the supplied weights literally, including zero weights. */
typedef struct {float f[13],w[8];} sho_weighted_vertex109;
typedef struct {
 uint32_t address,index_address,vtype,count,stride,index_bytes,source_bytes;
 int col_off,pos_off,tex_off,norm_off,want_normal;
 uint32_t colour;float uv[4];unsigned tex_w,tex_h,bones;
} sho_weighted_key109;
typedef int (*sho_weighted_decode109)(const sho_weighted_key109*,sho_weighted_vertex109*);
typedef struct {
 sho_weighted_key109 key;uint64_t source_gen,index_gen,pinned_epoch,age;
 unsigned char *raw;int valid;
} sho_weighted_entry109;
/* Only state read by the decoder belongs in the decoded-geometry key.
 * The decoder still receives the original key and current GE state. */
static sho_weighted_key109 sho_weighted_key131(const sho_weighted_key109 *input){
 sho_weighted_key109 k=*input;
 if(k.col_off>=0&&((k.vtype>>2)&7u)>=4u)k.colour=0;
 if(k.tex_off<0||!(k.vtype&3u)){memset(k.uv,0,sizeof k.uv);k.tex_w=k.tex_h=0;}
 if(k.norm_off<0||!((k.vtype>>5)&3u))k.want_normal=0;
 if(!k.index_bytes)k.index_address=0;
 return k;
}
typedef struct {sho_weighted_entry109 e[SHO_W109_SLOTS];uint64_t age;
 unsigned hit131,miss131;} sho_weighted_cache109;
static int sho_weighted_lookup109(sho_weighted_cache109 *c,const sho_weighted_key109 *k,
 const void *src,const void *idx,uint64_t sg,uint64_t ig,unsigned *refreshed){
 sho_weighted_key109 canonical=sho_weighted_key131(k);k=&canonical;
 *refreshed=0;c->hit131=c->miss131=0;
 for(unsigned i=0;i<SHO_W109_SLOTS;i++){
  sho_weighted_entry109 *e=c->e+i;
  if(!e->valid||memcmp(&e->key,k,sizeof *k))continue;
  if(e->source_gen!=sg||e->index_gen!=ig){
   unsigned changed=0;
   if(memcmp(e->raw,src,k->source_bytes))changed|=1;
   if(k->index_bytes&&memcmp(e->raw+k->source_bytes,idx,k->index_bytes))changed|=2;
   if(changed){c->miss131|=changed;continue;}
   e->source_gen=sg;e->index_gen=ig;*refreshed=1;
  }
  c->miss131=0;e->age=++c->age;return (int)i;
 }
 /* Large streaming meshes may move between guest buffers. Generations from
  * different addresses are never evidence of equality: compare both complete
  * snapshots. Rebinding CPU metadata does not alter queued GPU bytes/pins. */
 if(k->count>512){
  sho_weighted_key109 shape=*k;shape.address=shape.index_address=0;
  for(unsigned i=0;i<SHO_W109_SLOTS;i++){
   sho_weighted_entry109 *e=c->e+i;if(!e->valid)continue;
   if(e->key.address==k->address&&e->key.index_address==k->index_address)continue;
   sho_weighted_key109 other=e->key;other.address=other.index_address=0;
   if(memcmp(&shape,&other,sizeof shape))continue;
   unsigned changed=0;
   if(memcmp(e->raw,src,k->source_bytes))changed|=1;
   if(k->index_bytes&&memcmp(e->raw+k->source_bytes,idx,k->index_bytes))changed|=2;
   if(changed){c->miss131|=changed;continue;}
   c->hit131=1;c->miss131=0;e->key=*k;e->source_gen=sg;e->index_gen=ig;
   e->age=++c->age;*refreshed=1;return (int)i;
  }
 }
 if(!c->miss131)c->miss131=4; /* No compatible decoded-state entry. */
 return -1;
}
static int sho_weighted_victim109(const sho_weighted_cache109 *c,uint64_t epoch){
 int slot=-1;uint64_t oldest=UINT64_MAX;
 for(unsigned i=0;i<SHO_W109_SLOTS;i++){
  if(!c->e[i].valid)return (int)i;
  if(c->e[i].pinned_epoch!=epoch&&c->e[i].age<oldest){slot=(int)i;oldest=c->e[i].age;}
 }return slot;
}
static int sho_weighted_store109(sho_weighted_cache109 *c,unsigned slot,const sho_weighted_key109 *k,
 const void *src,const void *idx,uint64_t sg,uint64_t ig){
 size_t n=(size_t)k->source_bytes+k->index_bytes;
 unsigned char *raw=malloc(n);if(!raw)return 0;
 memcpy(raw,src,k->source_bytes);if(k->index_bytes)memcpy(raw+k->source_bytes,idx,k->index_bytes);
 sho_weighted_entry109 *e=c->e+slot;free(e->raw);memset(e,0,sizeof *e);
 e->raw=raw;e->key=sho_weighted_key131(k);e->source_gen=sg;e->index_gen=ig;e->age=++c->age;e->valid=1;return 1;
}
static void sho_weighted_clear109(sho_weighted_cache109 *c){
 for(unsigned i=0;i<SHO_W109_SLOTS;i++)free(c->e[i].raw);memset(c,0,sizeof *c);
}
static int sho_weighted_finite109(const sho_weighted_vertex109 *v,unsigned n,const float *bones){
 for(unsigned i=0;i<n;i++){
  for(unsigned j=0;j<13;j++)if(!isfinite(v[i].f[j])||fabsf(v[i].f[j])>1e12f)return 0;
  for(unsigned j=0;j<8;j++)if(!isfinite(v[i].w[j])||fabsf(v[i].w[j])>1024)return 0;
 }
 for(unsigned j=0;j<96;j++)if(!isfinite(bones[j])||fabsf(bones[j])>1e12f)return 0;
 return 1;
}
/* Independent host oracle for the new shader, matching the existing float59
 * operation order. The exact GE CPU path remains the live fallback. */
static void sho_weighted_skin109(const sho_weighted_vertex109 *v,const float *b,psp_model_vertex *out){
 float p[3]={0},n[3]={0};
 for(unsigned i=0;i<8;i++)if(v->w[i]!=0){
  for(unsigned j=0;j<3;j++){
   p[j]+=v->w[i]*(((b[12*i+9+j]+b[12*i+j]*v->f[0])+b[12*i+3+j]*v->f[1])+b[12*i+6+j]*v->f[2]);
   n[j]+=v->w[i]*((b[12*i+j]*v->f[9]+b[12*i+3+j]*v->f[10])+b[12*i+6+j]*v->f[11]);
  }
 }
 memcpy(out->pos,p,12);memcpy(out->nrm,n,12);out->rgba=0;
 for(unsigned j=0;j<4;j++)out->rgba|=(uint32_t)lrintf(v->f[3+j]*255)<<(j*8);
 out->u=v->f[7];out->v=v->f[8];
}
#endif
