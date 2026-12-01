#ifndef SHO_GEOMETRY129_H
#define SHO_GEOMETRY129_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
/* Immutable raw36 meshes. Each allocation has its own stream base, so U16
 * indices do not impose a limit on the size of the entire cache. Retirement
 * uses completed-context epochs, never frame enqueue or a RAM generation. */
/* Claude 166: 1024 meshes / 32 MB (was 128 / 8 MB): early static submission
 * for every level (resident93.inc) puts the whole visible world here. */
#define SHO_G129_ENTRIES 1024
#define SHO_G129_PAGE 4096u
#define SHO_G129_PAGES 8192u
#define SHO_G129_HASH 4096u
typedef struct {
 uint32_t address,bytes,count,page,pages;
 uint64_t generation,epoch;
 unsigned char *snapshot;
 int valid;
} sho_geometry129_entry;
typedef struct {
 unsigned char *gpu;
 unsigned char used[SHO_G129_PAGES];
 sho_geometry129_entry entries[SHO_G129_ENTRIES];
 uint16_t index[SHO_G129_HASH];   /* entry+1 last seen for an address hash */
 uint64_t hits,rechecks,copies,copy_bytes,pressure,nonfinite;
} sho_geometry129_cache;
static int sho_geometry129_finite(const void *source,unsigned count){
 const unsigned char *p=source;
 for(unsigned i=0;i<count;i++,p+=36)for(unsigned k=0;k<9;k++){
  if(k==2)continue; /* packed RGBA, not a float */
  float x;memcpy(&x,p+4*k,4);if(!isfinite(x))return 0;
 }
 return 1;
}
static void sho_geometry129_drop(sho_geometry129_cache *c,sho_geometry129_entry *e){
 for(unsigned k=0;k<e->pages;k++)c->used[e->page+k]=0;
 free(e->snapshot);memset(e,0,sizeof *e);
}
static int sho_geometry129_pages(sho_geometry129_cache *c,unsigned n){
 unsigned run=0;
 for(unsigned i=0;i<SHO_G129_PAGES;i++){
  run=c->used[i]?0:run+1;if(run==n)return (int)(i+1-n);
 }
 return -1;
}
static sho_geometry129_entry *sho_geometry129_get(sho_geometry129_cache *c,
 uint32_t address,unsigned count,const void *source,uint64_t generation,uint64_t epoch){
 if(!source||!c->gpu||count<3||count>65535)return NULL;
 unsigned bytes=count*36u;
 const unsigned h=((address>>2)^(address>>14)^count)&(SHO_G129_HASH-1);
 for(unsigned pass=0;pass<2;pass++){
  /* pass 0: the entry this hash last named; pass 1: all of them */
  unsigned first=0,last=SHO_G129_ENTRIES;
  if(!pass){if(!c->index[h])continue;first=c->index[h]-1u;last=first+1;}
  for(unsigned i=first;i<last;i++){
   sho_geometry129_entry *e=&c->entries[i];
   if(!e->valid||e->address!=address||e->count!=count)continue;
   if(e->generation!=generation){
    c->rechecks++;if(memcmp(e->snapshot,source,bytes))continue;
    e->generation=generation; /* a neighbouring granule write changed no vertex */
   }
   /* Used by the current context: not a retirement candidate until it completes. */
   if(e->epoch<epoch)e->epoch=epoch;
   c->index[h]=(uint16_t)(i+1u);c->hits++;return e;
  }
 }
 if(!sho_geometry129_finite(source,count)){c->nonfinite++;return NULL;}
 sho_geometry129_entry *slot=NULL;
 for(unsigned i=0;i<SHO_G129_ENTRIES;i++)if(!c->entries[i].valid){slot=&c->entries[i];break;}
 if(!slot)for(unsigned i=0;i<SHO_G129_ENTRIES;i++)if(c->entries[i].epoch<epoch){
  slot=&c->entries[i];sho_geometry129_drop(c,slot);break;
 }
 if(!slot){c->pressure++;return NULL;}
 unsigned pages=(bytes+SHO_G129_PAGE-1)/SHO_G129_PAGE;
 int page=sho_geometry129_pages(c,pages);
 for(unsigned i=0;page<0&&i<SHO_G129_ENTRIES;i++){
  sho_geometry129_entry *e=&c->entries[i];
  if(e->valid&&e->epoch<epoch){sho_geometry129_drop(c,e);page=sho_geometry129_pages(c,pages);}
 }
 if(page<0){c->pressure++;return NULL;}
 unsigned char *snapshot=malloc(bytes);if(!snapshot)return NULL;
 memcpy(snapshot,source,bytes);memcpy(c->gpu+(unsigned)page*SHO_G129_PAGE,snapshot,bytes);
 for(unsigned i=0;i<pages;i++)c->used[(unsigned)page+i]=1;
 *slot=(sho_geometry129_entry){address,bytes,count,(unsigned)page,pages,generation,epoch,snapshot,1};
 c->index[h]=(uint16_t)(slot-c->entries+1);
 c->copies++;c->copy_bytes+=bytes;return slot;
}
#endif
