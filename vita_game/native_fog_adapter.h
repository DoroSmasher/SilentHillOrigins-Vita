#ifndef SHO_NATIVE_FOG_ADAPTER_H
#define SHO_NATIVE_FOG_ADAPTER_H
#include "native_fog.h"
#include "native_camera.h"
#include "native_scene.h"
/* Bounded reads of game object data. The owner holds a read epoch throughout
   capture; this is neither a command decoder nor a register-machine interface. */
typedef int (*native_data_read)(void *,uint32_t,void *,size_t);
typedef int (*native_fog_asset_lookup)(void *,uint32_t,native_fog_material *);
typedef struct {
 native_data_read read;native_fog_asset_lookup asset;void *context;
 uint32_t address_min,address_limit;
} native_fog_adapter;
/* Origins visual-field object: particle array +76/count +80, texture raster
   +72, extent +88, intensity +92, height fade +96, radius +100, frame +56;
   the frame's modelling-matrix height is +68.
   The captured native camera and origin are values from the same read epoch. */
typedef struct {
 uint64_t frame_id;native_fog_camera camera;
 float camera_origin[3],camera_position[3],camera_forward[3],near_plane;
 float height_offset;
} native_fog_capture_context;
int native_fog_import_field(const native_fog_adapter *,uint32_t object,
 const native_fog_capture_context *,native_fog_frame *dst,native_fog_frame *scratch);
/* Traverse the visual-field linked list (+64 next) within one read epoch.
   Append in game order, retaining separate materials. On any malformed field,
   cycle, or capacity failure, restore the scene's prior visible batch counts.
   The two scratch frames are caller-owned, never large automatic stack arrays. */
int native_fog_import_fields(const native_fog_adapter *,uint32_t head,
 const native_fog_capture_context *,native_scene_frame *,native_fog_frame *,native_fog_frame *);
/* Read RwCamera data (+4 frame, +104 view window, +120 view offset,
   +128/+132 clipping) and the frame's +80 LTM. Projection/depth policy is
   chosen by the native scene owner, not inferred from old render commands. */
int native_fog_import_camera(const native_fog_adapter *,uint32_t camera_object,
 uint64_t frame_id,uint64_t camera_revision,const float origin[3],unsigned orthographic,
 unsigned reverse_depth,native_fog_capture_context *);
#endif
