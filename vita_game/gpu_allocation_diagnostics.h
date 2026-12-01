#ifndef SHO_GPU_ALLOCATION_DIAGNOSTICS_H
#define SHO_GPU_ALLOCATION_DIAGNOSTICS_H
static _Thread_local const char *gpu_allocation_role="unspecified";
static _Thread_local unsigned gpu_allocation_fbp,gpu_allocation_zbp;
static void report_gpu_allocation_failure(unsigned,unsigned,int,int,int);
static void *alloc_gpu_named(unsigned,int,int,unsigned*,const char*,unsigned,unsigned);
#endif
