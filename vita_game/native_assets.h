#ifndef SHO_NATIVE_ASSETS_H
#define SHO_NATIVE_ASSETS_H
#include <stdatomic.h>
#include "native_scene.h"
enum {NATIVE_ASSET_SLOTS=512,NATIVE_ASSET_STORE_BUSY=-20,NATIVE_ASSET_NOT_FOUND=-21};
typedef void (*native_asset_dispose)(void *,const void *,size_t);
typedef struct {
 _Atomic uint32_t ownership;
 unsigned kind;uint64_t id,revision;
 const void *data;size_t bytes;
 native_asset_dispose dispose;void *dispose_context;
} native_asset_slot;
typedef struct {native_asset_slot slots[NATIVE_ASSET_SLOTS];} native_asset_store;
void native_assets_init(native_asset_store *);
/* One asset-loader owner publishes/removes immutable native resource objects.
   retain/release work on producer and renderer; payload may be read only while
   its exact revision is retained. Busy publication never disposes either value. */
int native_assets_publish(native_asset_store *,unsigned,uint64_t,uint64_t,const void *,size_t,native_asset_dispose,void *);
int native_assets_retain(void *,unsigned,uint64_t,uint64_t);
void native_assets_release(void *,unsigned,uint64_t,uint64_t);
const void *native_assets_get(native_asset_store *,unsigned,uint64_t,uint64_t,size_t *);
int native_assets_remove(native_asset_store *,unsigned,uint64_t,uint64_t);
#endif
