#include "asset93.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define ASSET_BUCKETS 65536u
static uint32_t word93(const unsigned char *p){uint32_t x;memcpy(&x,p,4);return x;}
static uint32_t hash93(const unsigned char *p){
 uint32_t h=2166136261u;for(unsigned i=0;i<36;i++)h=(h^p[i])*16777619u;return h;
}
void sho_asset93_close(sho_asset93_bank *b){free(b->records);free(b->buckets);free(b->refs);memset(b,0,sizeof *b);}
int sho_asset93_open(sho_asset93_bank *b,const void *source,size_t size){
 memset(b,0,sizeof *b);const unsigned char *data=source;
 if(!data||size<16||memcmp(data,"SHORES93",8))return 0;
 uint32_t n=word93(data+8),bytes=word93(data+12);
 if(!n||n>1024||!bytes||bytes>8*1024*1024||16ull+n*16ull+bytes!=size)return 0;
 b->records=calloc(n,sizeof *b->records);if(!b->records)return 0;
 b->count=n;b->bytes=bytes;b->body=data+16+n*16;
 uint64_t vertices=0,expected=0;
 for(unsigned i=0;i<n;i++){
  const unsigned char *r=data+16+i*16;sho_asset93_record *o=b->records+i;
  *o=(sho_asset93_record){word93(r),word93(r+4),word93(r+8),word93(r+12)};
  if(o->offset!=expected||o->vertices<3||o->vertices>65535||o->stride!=36||o->vtype!=0x1ff)goto fail;
  expected+=(uint64_t)o->vertices*36;vertices+=o->vertices;if(expected>bytes)goto fail;
  for(unsigned j=0;j<o->vertices;j++)for(unsigned k=0;k<9;k++){
   if(k==2)continue;float x;memcpy(&x,b->body+o->offset+j*36+k*4,4);if(!isfinite(x))goto fail;
  }
 }
 if(expected!=bytes||vertices>250000)goto fail;
 b->buckets=malloc(ASSET_BUCKETS*4);b->refs=malloc((size_t)vertices*sizeof *b->refs);
 if(!b->buckets||!b->refs)goto fail;
 for(unsigned i=0;i<ASSET_BUCKETS;i++)b->buckets[i]=UINT32_MAX;
 for(unsigned i=0;i<n;i++)for(unsigned j=0;j<b->records[i].vertices;j++){
  unsigned bucket=hash93(b->body+b->records[i].offset+j*36)&(ASSET_BUCKETS-1),id=b->ref_count++;
  b->refs[id]=(sho_asset93_ref){i,j,b->buckets[bucket]};b->buckets[bucket]=id;
 }
 return 1;
 fail:sho_asset93_close(b);return 0;
}
static unsigned asset_binding_bucket(uint32_t address,unsigned bytes){
 uint32_t key=(address>>2)*2654435761u ^ bytes*2246822519u;
 return (key^(key>>16))&1023u;
}
/* Fixed-size CPU-native index; exact keys/generations still decide every hit.
 * Unlink the FIFO victim from its own bucket before reusing its slot. Neither
 * a hash collision nor a cached negative can bypass the content comparison. */
static void asset_binding_remove(sho_asset93_bank *b,unsigned slot){
 sho_asset93_binding *x=b->bindings+slot;
 if(!x->valid)return;
 uint16_t *link=&b->binding_heads[asset_binding_bucket(x->address,x->bytes)];
 while(*link&&*link!=slot+1)link=&b->binding_next[*link-1];
 if(*link)*link=b->binding_next[slot];
 b->binding_next[slot]=0;x->valid=0;
}
int sho_asset93_find(sho_asset93_bank *b,uint32_t address,const void *source,unsigned vertices,
 sho_asset93_generation generation,uint32_t *offset){
 if(!b->body||!source||!vertices||vertices>65535||!generation||!offset)return 0;
 address&=0x3fffffffu;unsigned bytes=vertices*36;
 /* Only ordinary guest RAM: no in-flight framebuffer can alias a static source. */
 if(address<0x08000000u||(uint64_t)address+bytes>0x0a000000ull)return 0;
 b->probes++;b->version_checks++;uint64_t gen=generation(address,bytes);
 unsigned binding_bucket=asset_binding_bucket(address,bytes);
 for(unsigned node=b->binding_heads[binding_bucket];node;node=b->binding_next[node-1]){
  unsigned i=node-1;b->binding_steps++;
  sho_asset93_binding *x=b->bindings+i;
  if(x->valid&&x->address==address&&x->bytes==bytes){
   if(x->generation==gen){b->hits++;*offset=x->offset;return x->hit;}
   b->invalidations++;asset_binding_remove(b,i);break;
  }
 }
 const unsigned char *p=source;unsigned bucket=hash93(p)&(ASSET_BUCKETS-1);int found=0;uint32_t result=0;
 for(unsigned id=b->buckets[bucket];id!=UINT32_MAX;id=b->refs[id].next){
  const sho_asset93_ref *r=b->refs+id;const sho_asset93_record *a=b->records+r->asset;
  if(vertices>a->vertices-r->vertex)continue;
  unsigned pos=a->offset+r->vertex*36;
  b->comparisons++;b->compared_bytes+=bytes;
  if(!memcmp(p,b->body+pos,bytes)){result=pos;found=1;break;}
 }
 unsigned slot=b->hand++%512;asset_binding_remove(b,slot);
 sho_asset93_binding *x=b->bindings+slot;
 *x=(sho_asset93_binding){address,bytes,result,gen,1,found};
 b->binding_next[slot]=b->binding_heads[binding_bucket];b->binding_heads[binding_bucket]=(uint16_t)(slot+1);
 *offset=result;return found;
}
