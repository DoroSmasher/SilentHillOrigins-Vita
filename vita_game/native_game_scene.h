#ifndef SHO_NATIVE_GAME_SCENE_H
#define SHO_NATIVE_GAME_SCENE_H
#include "native_fog_adapter.h"

/* The game owner freezes object/frame data, animation palettes AND native
   resource bindings for one epoch. No old render callbacks are invoked. */
enum {NATIVE_GAME_SKELETON_BONES=128};
typedef struct {
 uint64_t mesh,mesh_revision,material,material_revision;
 unsigned palette_count;uint16_t palette[NATIVE_SCENE_BONES];
} native_game_part;
typedef struct {
 const native_game_part *parts;unsigned part_count,bone_count;
 const float (*bones)[16]; /* Full native skeleton, model-local matrices.
    Each part gathers its own <=8 entries via palette; count0 is unskinned. */
} native_game_binding;
typedef struct {
 native_data_read read;
 int (*begin_read)(void *);
 void (*end_read)(void *);
 int (*resolve)(void *,uint32_t atomic_object,uint32_t geometry_object,native_game_binding *);
 void *context;uint32_t address_min,address_limit;
} native_game_reader;
typedef struct {
 uint64_t frame_id,camera_revision;
 uint32_t camera_object;
 const uint32_t *clumps;unsigned clump_count;
 /* World sectors are already owned native models from the asset loader.
    Preserve their source order before live actors; no old render records. */
 const native_scene_model *world_models;unsigned world_model_count;
 const native_fog_frame *const *fog_batches;unsigned fog_count;
 float origin[3];unsigned orthographic,reverse_depth;
 /* Explicit render-domain selection, normal world uses0x3f to exclude the
    mirror-only group6. Zero group byte denotes an ungrouped atomic. */
 unsigned atomic_group_mask;
} native_game_frame_request;
enum {NATIVE_GAME_MAX_CLUMPS=64,NATIVE_GAME_DIRTY_FRAME=-30};
typedef struct {
 native_scene_frame frame; /* caller-owned scratch, never a large stack local */
 uint32_t visited[NATIVE_SCENE_MODELS];unsigned visited_count,atomic_count;
} native_game_scene_scratch;
/* Origins layouts independently checked in object traversal:
   clump+8 circular atomic list; atomic+64 intrusive link; flags+2 mask0x04;
   frame+4, geometry+24; frame LTM+80 (padded RwMatrix).
   Root frame pointer+160/dirty flag root+3 bit1 are checked: the owner must
   update dirty frame LTMs before entering the read epoch. Stale matrices
   return NATIVE_GAME_DIRTY_FRAME instead of invoking old update callbacks.
   Output lease is unchanged on failure. Prior published frames stay valid. */
int native_game_scene_publish(const native_game_reader *,const native_game_frame_request *,
 native_scene_pool *,native_game_scene_scratch *,native_scene_lease *);
#endif
