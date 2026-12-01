/* Frozen-bank fog depth reuse. The plan never borrows live guest RAM. */
#ifndef SHO_FOG191_H
#define SHO_FOG191_H
#include <stdint.h>
#include <string.h>
#include <math.h>
#define SHO_FOG191_RECORDS 512u
typedef struct {
 uint32_t target,depth,stride,fmt,primitive,count,va,ia,vtype,texture;
 uint64_t va_version,ia_version;
 float position[144]; /* world, view, projection, bones, morph weights */
 float viewport[6]; /* xs,ys,centre minus offset x/y,zs,zc */
 int scissor[4],clear,clear_z,ztest,zwrite,zfunc,cull,clamp,stencil,alpha_ref;
 uint32_t mask;
} sho_fog191_desc;
typedef struct {
 unsigned begin,end,source,skipped,vertices,retained;
 unsigned char skip[SHO_FOG191_RECORDS];
 float map[4]; /* main guest x/y = fog guest x/y * xy + zw */
} sho_fog191_plan;
static inline int sho_fog191_geometry(const sho_fog191_desc *d){
 return !d->clear&&d->primitive>=3&&d->primitive<=5&&!(d->vtype&0x800000u);
}
static inline int sho_fog191_pair(const sho_fog191_desc *a,const sho_fog191_desc *b){
 return a->primitive==b->primitive&&a->count==b->count&&a->va==b->va&&a->ia==b->ia&&
  a->vtype==b->vtype&&a->va_version==b->va_version&&a->ia_version==b->ia_version&&
  !memcmp(a->position,b->position,sizeof a->position)&&a->zfunc==b->zfunc&&
  a->cull==b->cull&&a->clamp==b->clamp&&!a->stencil&&!b->stencil&&
  a->viewport[4]==b->viewport[4]&&a->viewport[5]==b->viewport[5];
}
/* Bucket the inexpensive necessary geometry keys, then keep the ORIGINAL
 * exact pair predicate (including every matrix/bone/morph bit). Hashes never
 * prove equality. Reverse insertion preserves earliest-match source/remap.
 * Index lifetime is just this immutable bank; no cross-frame cache or fence. */
#define SHO_FOG191_BUCKETS 1024u
typedef struct {uint16_t head[SHO_FOG191_BUCKETS],next[SHO_FOG191_RECORDS];} sho_fog191_index;
static inline unsigned sho_fog191_bucket(const sho_fog191_desc *d){
 uint32_t h=d->va^(d->ia*0x9e3779b9u)^(d->count*0x85ebca6bu)^(d->vtype*33u)^d->primitive;
 h^=(uint32_t)d->va_version^(uint32_t)(d->va_version>>32);
 h^=(uint32_t)d->ia_version^(uint32_t)(d->ia_version>>32);
 h^=h>>16;h*=0x7feb352du;h^=h>>15;return h&(SHO_FOG191_BUCKETS-1);
}
static inline void sho_fog191_index_add(sho_fog191_index *x,const sho_fog191_desc *d,unsigned i){
 unsigned h=sho_fog191_bucket(d+i);x->next[i]=x->head[h];x->head[h]=(uint16_t)(i+1);
}
static inline unsigned sho_fog191_index_find(const sho_fog191_index *x,const sho_fog191_desc *d,
 const sho_fog191_desc *b,unsigned missing){
 unsigned ref=x->head[sho_fog191_bucket(b)];
 while(ref){unsigned i=ref-1;if(sho_fog191_pair(d+i,b))return i;ref=x->next[i];}
 return missing;
}
static inline int sho_fog191_build(const sho_fog191_desc *d,unsigned n,sho_fog191_plan *p){
 memset(p,0,sizeof *p);if(!n||n>SHO_FOG191_RECORDS)return 0;
 unsigned begin=n,end=n,main_begin=n,main_end=n;
 /* One contiguous known fog target after a complete main target segment. */
 for(unsigned i=0;i<n;i++)if(d[i].target==0x04170000u){begin=i;break;}
 if(begin==n||!d[begin].clear||!d[begin].clear_z)return 0;
 for(end=begin+1;end<n&&d[end].target==0x04170000u;end++);
 for(unsigned i=end;i<n;i++)if(d[i].target==0x04170000u)return 0;
 for(unsigned i=0;i<begin;i++)if(d[i].target==0x0404c000u&&d[i].clear&&d[i].clear_z)main_begin=i;
 if(main_begin==n)return 0;
 main_end=main_begin+1;while(main_end<begin&&d[main_end].target==0x0404c000u)main_end++;
 if(main_end!=begin)return 0;
 if(d[main_begin].stride!=512||d[main_begin].fmt!=3||d[main_begin].depth!=0x04000000u)return 0;
 sho_fog191_index main_index={0};
 for(unsigned j=main_end;j>main_begin+1;){j--;
  if(sho_fog191_geometry(d+j)&&d[j].ztest&&d[j].zwrite)sho_fog191_index_add(&main_index,d,j);
 }
 unsigned source=n,first=n,matched=0;
 for(unsigned i=begin+1;i<end;i++){
  const sho_fog191_desc *b=d+i;
  if(!sho_fog191_geometry(b)||!b->zwrite)continue;
  if(!b->ztest||b->mask!=0x00ffffffu||b->depth!=0x041c0000u||b->stride!=512||b->fmt!=3)return 0;
  unsigned j=sho_fog191_index_find(&main_index,d,b,main_end);
  if(j==main_end)return 0;
  if(first==n){first=i;source=j;}
  /* Every draw must use the same coordinate remap, not just the same camera. */
  float map[4];
  for(unsigned k=0;k<2;k++){
   if(!isfinite(b->viewport[k])||fabsf(b->viewport[k])<1e-9f)return 0;
   map[k]=d[j].viewport[k]/b->viewport[k];
   map[k+2]=d[j].viewport[k+2]-map[k]*b->viewport[k+2];
   if(!isfinite(map[k])||!isfinite(map[k+2])||map[k]<=0)return 0;
  }
  if(matched){
   for(unsigned k=0;k<4;k++)if(fabsf(map[k]-p->map[k])>1e-5f)return 0;
   if(memcmp(b->scissor,d[first].scissor,sizeof b->scissor))return 0;
  }
  if(b->scissor[0]<0||b->scissor[1]<0||b->scissor[2]<b->scissor[0]||b->scissor[3]<b->scissor[1])return 0;
  memcpy(p->map,map,sizeof map);matched++;
  if(b->texture){p->retained++;continue;}
  p->skip[i]=1;p->skipped++;p->vertices+=b->count;
 }
 if(!p->skipped||first==n)return 0;
 /* No extra main depth writer may introduce unrelated occlusion. */
 sho_fog191_index fog_index={0};
 for(unsigned i=end;i>begin+1;){i--;if(d[i].zwrite)sho_fog191_index_add(&fog_index,d,i);}
 for(unsigned j=main_begin+1;j<main_end;j++)if(sho_fog191_geometry(d+j)&&d[j].zwrite){
  unsigned i=sho_fog191_index_find(&fog_index,d,d+j,end);
  if(i==end)return 0;
 }
 p->begin=first;p->end=end;p->source=source;return 1;
}
#endif
