#ifndef SHO_REGION197_H
#define SHO_REGION197_H
#include <stdint.h>
#include <string.h>
#define SHO_REGION197_TARGETS 64u
typedef struct {uint32_t address,stride,fmt;int x0,y0,x1,y1;} sho_region197_desc;
typedef struct {sho_region197_desc d;unsigned valid;} sho_region197_entry;
typedef struct {sho_region197_entry entries[SHO_REGION197_TARGETS];unsigned count,valid;} sho_region197_plan;
static inline int sho_region197_add(sho_region197_plan *p,const sho_region197_desc *d){
 if(!p->valid)return 0;
 if(!d->address||!d->stride||d->fmt>3||d->x0<0||d->y0<0||d->x1<d->x0||d->y1<d->y0||d->x1>1023||d->y1>1023){p->valid=0;return 0;}
 unsigned i=0;for(;i<p->count;i++)if(p->entries[i].d.address==d->address)break;
 if(i==p->count){if(i==SHO_REGION197_TARGETS){p->valid=0;return 0;}p->entries[i]=(sho_region197_entry){*d,1};p->count++;return 1;}
 sho_region197_entry *e=p->entries+i;
 if(e->d.stride!=d->stride||e->d.fmt!=d->fmt){e->valid=0;return 1;}
 if(d->x0<e->d.x0)e->d.x0=d->x0;if(d->y0<e->d.y0)e->d.y0=d->y0;
 if(d->x1>e->d.x1)e->d.x1=d->x1;if(d->y1>e->d.y1)e->d.y1=d->y1;
 return 1;
}
#define SHO_REGION198_RECORDS 512u
typedef struct {sho_region197_entry segments[SHO_REGION198_RECORDS];unsigned record_segment[SHO_REGION198_RECORDS],count,records,valid;} sho_region198_plan;
static inline void sho_region198_init(sho_region198_plan *p,unsigned records){
 memset(p,0,sizeof *p);p->records=records;p->valid=records<=SHO_REGION198_RECORDS;
 for(unsigned i=0;i<SHO_REGION198_RECORDS;i++)p->record_segment[i]=UINT32_MAX;
}
static inline int sho_region198_add(sho_region198_plan *p,unsigned record,const sho_region197_desc *d){
 if(!p->valid||record>=p->records||!d->address||!d->stride||d->fmt>3||d->x0<0||d->y0<0||d->x1<d->x0||d->y1<d->y0||d->x1>1023||d->y1>1023){p->valid=0;return 0;}
 unsigned i=p->count;
 if(i){sho_region197_desc *last=&p->segments[i-1].d;if(last->address==d->address&&last->stride==d->stride&&last->fmt==d->fmt)i--;}
 if(i==p->count){if(i==SHO_REGION198_RECORDS){p->valid=0;return 0;}p->segments[i]=(sho_region197_entry){*d,1};p->count++;}
 else{sho_region197_desc *a=&p->segments[i].d;
  if(d->x0<a->x0)a->x0=d->x0;if(d->y0<a->y0)a->y0=d->y0;
  if(d->x1>a->x1)a->x1=d->x1;if(d->y1>a->y1)a->y1=d->y1;
 }
 p->record_segment[record]=i;return 1;
}
/* A deferred packet for another target cannot inherit the new record's bound.
 * Return NULL so caller uses the conservative whole-bank target union. */
static inline const sho_region197_entry *sho_region198_select(const sho_region198_plan *p,unsigned record,uint32_t address,unsigned stride,unsigned fmt){
 if(!p->valid||record>=p->records)return NULL;
 unsigned i=p->record_segment[record];if(i>=p->count)return NULL;
 const sho_region197_entry *e=p->segments+i;
 return e->valid&&e->d.address==address&&e->d.stride==stride&&e->d.fmt==fmt?e:NULL;
}
/* Scene owns a copy of the future-run union before packets are deferred.
 * Advancing the executor's record (including FINISH/PRESENT) cannot change it. */
typedef struct {sho_region197_entry entry;unsigned segment,valid;} sho_region198_owner;
static inline void sho_region198_claim(sho_region198_owner *o,const sho_region198_plan *p,unsigned record,uint32_t address,unsigned stride,unsigned fmt){
 memset(o,0,sizeof *o);o->segment=UINT32_MAX;
 const sho_region197_entry *e=sho_region198_select(p,record,address,stride,fmt);
 if(e){o->entry=*e;o->segment=p->record_segment[record];o->valid=1;}
}
static inline int sho_region198_split(const sho_region198_owner *o,const sho_region198_plan *p,unsigned record,uint32_t address,unsigned stride,unsigned fmt){
 if(!o->valid)return 0; /* Existing bank-wide bound already covers every run. */
 const sho_region197_entry *e=sho_region198_select(p,record,address,stride,fmt);
 return !e||o->segment!=p->record_segment[record];
}
/* Extent exclusive in physical pixels; output inclusive at full tile edge.
 * No origin shift: right-edge cells still cover origin->xMax. */
static inline int sho_region197_extent(unsigned w,unsigned h,uint64_t xend,uint64_t yend,unsigned *xm,unsigned *ym){
 if(!w||!h||!xend||!yend)return 0;
 if(xend>w)xend=w;if(yend>h)yend=h;
 uint64_t x=(xend+31)&~UINT64_C(31),y=(yend+31)&~UINT64_C(31);
 if(x>w)x=w;if(y>h)y=h;*xm=(unsigned)x-1;*ym=(unsigned)y-1;return 1;
}
#endif
