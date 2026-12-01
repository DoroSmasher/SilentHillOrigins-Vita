#ifndef SHO_NATIVE_FOG_H
#define SHO_NATIVE_FOG_H
#include <stddef.h>
#include <stdint.h>

/* Values owned by the native scene frame. No guest addresses or command state.
 * The scene publisher owns this storage until its existing GPU fence completes. */
enum { NATIVE_FOG_MAX_PARTICLES=4096 };
typedef struct {
 float centre[3],half_size[2],colour[4];
} native_fog_particle;
typedef struct {
 float centre[3],half_extent[3],velocity[3];
 float noise_scale,noise_offset[2],turbulence;
 const float *noise64; /* Immutable native 64x64 asset, or NULL for no turbulence. */
} native_fog_field;
typedef struct {
 float view_projection[16],right[3],up[3];
 uint64_t revision;
} native_fog_camera;
typedef struct {
 uint64_t texture_asset,texture_revision;
 float uv_rect[4]; /* Normalized native asset coordinates: left,top,right,bottom. */
} native_fog_material;
typedef struct {
 uint64_t frame_id;
 native_fog_camera camera;
 native_fog_material material;
 unsigned count;
 native_fog_particle particles[NATIVE_FOG_MAX_PARTICLES];
} native_fog_frame;
/* A bounded view into an immutable scene-owned particle arena. Different
   materials share the arena, but never share GPU output buffer ranges. */
typedef struct {
 uint64_t frame_id;
 const native_fog_camera *camera;
 const native_fog_material *material;
 const native_fog_particle *particles;
 unsigned count;
} native_fog_view;
native_fog_view native_fog_frame_view(const native_fog_frame *);
int native_fog_view_validate(const native_fog_view *,uint64_t,uint64_t);
/* One quad per instance. Projection and homogeneous clipping are GPU work. */
typedef struct {
 float centre[3],corner[2],half_size[2],uv[2],colour[4];
} native_fog_vertex;
enum {
 NATIVE_FOG_OK=0,NATIVE_FOG_BAD_INPUT=-1,NATIVE_FOG_CAPACITY=-2,
 NATIVE_FOG_FRAME_MISMATCH=-3,NATIVE_FOG_ASSET_MISMATCH=-4
};
int native_fog_update(native_fog_particle *particles,unsigned count,const native_fog_field *field,
 float delta_seconds,native_fog_particle *scratch,size_t scratch_capacity);
int native_fog_camera_valid(const native_fog_camera *camera);
int native_fog_validate(const native_fog_frame *frame,uint64_t frame_id,uint64_t camera_revision);
int native_fog_capture(native_fog_frame *dst,uint64_t frame_id,
 const native_fog_camera *camera,const native_fog_material *material,
 const native_fog_particle *particles,unsigned count);
int native_fog_build(const native_fog_frame *frame,uint64_t scene_frame_id,
 uint64_t scene_camera_revision,uint64_t texture_asset,uint64_t texture_revision,
 native_fog_vertex *vertices,size_t vertex_capacity,uint16_t *indices,
 size_t index_capacity,unsigned *quads);
int native_fog_view_build(const native_fog_view *,uint64_t,uint64_t,uint64_t,uint64_t,
 native_fog_vertex *,size_t,uint16_t *,size_t,unsigned *);
#endif
