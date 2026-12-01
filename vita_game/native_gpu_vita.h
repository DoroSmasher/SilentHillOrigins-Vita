#ifndef SHO_NATIVE_GPU_VITA_H
#define SHO_NATIVE_GPU_VITA_H
#include <stdatomic.h>
#include "native_asset_loader.h"
typedef struct {
 _Atomic unsigned allocations,bytes;
 _Atomic int last_error;
} native_gpu_vita;
/* Dedicated mapped GPU input allocations. Does not borrow a display overlay,
   the old renderer's allocator tables, or an untracked libc allocation.
   Caller releases only after all frame leases / real GPU fences have retired. */
native_gpu_allocator native_gpu_vita_init(native_gpu_vita *);
#endif
