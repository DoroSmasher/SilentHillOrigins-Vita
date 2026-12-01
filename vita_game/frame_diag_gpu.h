#ifndef SHO_FRAME_DIAG_GPU_H
#define SHO_FRAME_DIAG_GPU_H
#include <stdint.h>
/* Only copied metadata; never a retained record/texture/vertex pointer. */
typedef struct {
 unsigned shader,mask,enable,depth_func,depth_write,blend_op,blend_src,blend_dst,blend_force,primitive,pass_type;
 uint64_t calls,indices,scissor_area_upper;
} frame_diag_gpu_group;
typedef struct {
 uint64_t ticket,native_frame,display,begin_us,end_begin_us;
 unsigned first_record,last_record,width,height,zbp,groups,group_overflow;
 uint64_t clears,draws,split_draws,indices,geometry_hash,metadata_us;
 frame_diag_gpu_group group[24];
} frame_diag_gpu_meta;
#endif
