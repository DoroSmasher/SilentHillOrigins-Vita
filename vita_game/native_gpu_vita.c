#include "native_gpu_vita.h"
#include <psp2/kernel/sysmem.h>
#include <stdint.h>
#include <string.h>
static int allocate_input(void *context,size_t bytes,size_t alignment,native_gpu_allocation *out){
 native_gpu_vita *owner=context;
 if(!owner||!out||!bytes||bytes>UINT32_MAX-4095u||!alignment||alignment>4096||
    (alignment&(alignment-1)))return NATIVE_FOG_BAD_INPUT;
 *out=(native_gpu_allocation){0};
 unsigned size=((unsigned)bytes+4095u)&~4095u;
 SceUID block=sceKernelAllocMemBlock("native scene input",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,size,NULL);
 if(block<0){atomic_store(&owner->last_error,block);return block;}
 void *base=NULL;int rc=sceKernelGetMemBlockBase(block,&base);
 if(rc<0||!base){if(rc>=0)rc=NATIVE_FOG_BAD_INPUT;sceKernelFreeMemBlock(block);atomic_store(&owner->last_error,rc);return rc;}
 rc=sceGxmMapMemory(base,size,SCE_GXM_MEMORY_ATTRIB_READ);
 if(rc<0){sceKernelFreeMemBlock(block);atomic_store(&owner->last_error,rc);return rc;}
 /* Kernel allocation is page-aligned. Refuse an unexpected platform result. */
 if((uintptr_t)base%alignment){
  rc=sceGxmUnmapMemory(base);if(rc>=0)sceKernelFreeMemBlock(block);
  atomic_store(&owner->last_error,rc<0?rc:NATIVE_FOG_BAD_INPUT);return NATIVE_FOG_BAD_INPUT;
 }
 *out=(native_gpu_allocation){base,size,(uintptr_t)(unsigned)block+1u};
 atomic_fetch_add(&owner->allocations,1);atomic_fetch_add(&owner->bytes,size);return 0;
}
static void release_input(void *context,native_gpu_allocation allocation){
 native_gpu_vita *owner=context;
 if(!owner||!allocation.pixels||!allocation.token)return;
 int rc=sceGxmUnmapMemory(allocation.pixels);
 /* An unmap failure quarantines the allocation. Never free memory which may
    still be mapped to the GPU merely to balance the allocation counters. */
 if(rc<0){atomic_store(&owner->last_error,rc);return;}
 rc=sceKernelFreeMemBlock((SceUID)(allocation.token-1u));
 if(rc<0){atomic_store(&owner->last_error,rc);return;}
 atomic_fetch_sub(&owner->allocations,1);atomic_fetch_sub(&owner->bytes,(unsigned)allocation.bytes);
}
native_gpu_allocator native_gpu_vita_init(native_gpu_vita *owner){
 if(!owner)return (native_gpu_allocator){0};
 atomic_init(&owner->allocations,0);atomic_init(&owner->bytes,0);atomic_init(&owner->last_error,0);
 return (native_gpu_allocator){allocate_input,release_input,owner};
}
