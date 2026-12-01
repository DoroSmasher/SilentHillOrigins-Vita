#ifndef SHO_NATIVE_CAMERA_H
#define SHO_NATIVE_CAMERA_H
#include "native_fog.h"
/* Camera pose is a native world-space rigid transform. Projection is formed
   directly for GXM's [0,1] depth range; no inherited command state. */
typedef struct {
 float right[3],up[3],forward[3],position[3],origin[3];
 float view_window[2],view_offset[2],near_plane,far_plane;
 uint64_t revision;unsigned orthographic,reverse_depth;
} native_camera_pose;
int native_camera_build(const native_camera_pose *,native_fog_camera *);
#endif
