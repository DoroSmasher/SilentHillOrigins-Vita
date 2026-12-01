#ifndef SHO_NATIVE_ASSET_LOADER_H
#define SHO_NATIVE_ASSET_LOADER_H
#include "native_world_gxm.h"
#include "native_image.h"
typedef struct {void *pixels;size_t bytes;uintptr_t token;} native_gpu_allocation;
typedef struct {
 int (*allocate)(void *,size_t,size_t,native_gpu_allocation *);
 void (*release)(void *,native_gpu_allocation);
 void *context;
} native_gpu_allocator;
typedef struct {
 const float *positions,*normals,*uvs,*colours,*weights;
 const uint8_t *bones;
 const uint16_t *indices;
 size_t position_floats,normal_floats,uv_floats,colour_floats,weight_floats,bone_bytes,index_count;
 unsigned vertex_count,weights_per_vertex,triangle_strip;
} native_model_source;
typedef struct {
 float colour[4],alpha_cutoff;SceGxmCullMode cull;
 uint64_t texture_id,texture_revision;
} native_material_source;
/* These loaders consume frozen, typed asset spans. Object/file parsing must
   precede this boundary; no guest-generated draw buffer or command is accepted. */
int native_load_texture(native_asset_store *,const native_gpu_allocator *,uint64_t,uint64_t,
 const native_image_source *,unsigned linear_filter,unsigned repeat);
int native_load_mesh(native_asset_store *,const native_gpu_allocator *,uint64_t,uint64_t,const native_model_source *);
typedef struct {
 uint32_t resource_id,split_order,material_slot,palette_count;
 uint16_t palette[8];
} native_mesh_binding;
/* Converted native asset format SHONMSH1: 64-byte little-endian header,
   native float vertex attributes and triangle-list u16 indices. This format
   contains no source GPU layout, draw commands or game memory addresses.
   Binding output is committed only after successful immutable publication. */
int native_load_mesh_file(native_asset_store *,const native_gpu_allocator *,uint64_t,uint64_t,
 const void *,size_t,native_mesh_binding *);
int native_load_material(native_asset_store *,uint64_t,uint64_t,const native_material_source *);
typedef struct {
 int (*read)(void *,uint32_t,void *,size_t);
 void *context;uint32_t address_min,address_limit,plugin_offset;
 /* Explicit native loader policy; palette storage is not inferred from
    command state. Same packed colour formats as native_image_source. */
 unsigned palette_format;
} native_raster_reader;
/* Snapshot an Origins RwRaster (+8 palette, native plugin level-zero size /
   pixels, +80 format, +84 tiled flag) under the caller's read epoch, then
   upload an owned immutable texture. No source addresses survive this call. */
int native_load_raster(native_asset_store *,const native_gpu_allocator *,uint64_t,uint64_t,
 const native_raster_reader *,uint32_t raster,unsigned linear_filter,unsigned repeat);
#endif
