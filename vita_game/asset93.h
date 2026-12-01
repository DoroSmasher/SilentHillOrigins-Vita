#ifndef SHO_ASSET93_H
#define SHO_ASSET93_H
#include <stdint.h>
#include <stddef.h>
typedef struct {uint32_t offset,vertices,stride,vtype;} sho_asset93_record;
typedef struct {uint32_t asset,vertex,next;} sho_asset93_ref;
typedef struct {uint32_t address,bytes,offset;uint64_t generation;int valid,hit;} sho_asset93_binding;
typedef struct {
 const unsigned char *body;size_t bytes;sho_asset93_record *records;unsigned count;
 uint32_t *buckets;sho_asset93_ref *refs;unsigned ref_count;
 sho_asset93_binding bindings[512];unsigned hand;
 uint16_t binding_heads[1024],binding_next[512];
 uint64_t binding_steps;
 uint64_t probes,hits,version_checks,comparisons,compared_bytes,invalidations;
} sho_asset93_bank;
typedef uint64_t (*sho_asset93_generation)(uint32_t,unsigned);
int sho_asset93_open(sho_asset93_bank*,const void*,size_t);
void sho_asset93_close(sho_asset93_bank*);
int sho_asset93_find(sho_asset93_bank*,uint32_t,const void*,unsigned,sho_asset93_generation,uint32_t*);
#endif
