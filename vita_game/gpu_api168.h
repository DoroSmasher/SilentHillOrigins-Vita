#ifndef SHO_GPU_API168_H
#define SHO_GPU_API168_H
#include "frame_diag.h"
/* CPU1 only. Publisher reads/resets after the existing lifetime join.
 * API wall includes driver blocking; it is not a GPU timestamp. */
typedef struct { uint64_t calls[5],us[5],max_us[5]; } sho_gpu168_stats;
static sho_gpu168_stats gpu168;
#ifndef SHO_GPU168_CLOCK
#define SHO_GPU168_CLOCK() sceKernelGetProcessTimeWide()
#endif
#define SHO_GPU168(kind,call) ({ \
 int measure168_=render161_consumer; \
 uint64_t at168_=measure168_?SHO_GPU168_CLOCK():0; \
 int rc168_=(call); \
 if(measure168_){uint64_t dt168_=SHO_GPU168_CLOCK()-at168_; \
  gpu168.calls[kind]++;gpu168.us[kind]+=dt168_; \
  if(dt168_>gpu168.max_us[kind])gpu168.max_us[kind]=dt168_;} \
 rc168_; })
#define sceGxmBeginScene(...) FRAME_DIAG_CALL("sceGxmBeginScene",SHO_GPU168(0,sceGxmBeginScene(__VA_ARGS__)))
#define sceGxmEndScene(...) FRAME_DIAG_CALL("sceGxmEndScene",SHO_GPU168(1,sceGxmEndScene(__VA_ARGS__)))
#define sceGxmReserveVertexDefaultUniformBuffer(...) FRAME_DIAG_CALL("sceGxmReserveVertexDefaultUniformBuffer",SHO_GPU168(2,sceGxmReserveVertexDefaultUniformBuffer(__VA_ARGS__)))
#define sceGxmReserveFragmentDefaultUniformBuffer(...) FRAME_DIAG_CALL("sceGxmReserveFragmentDefaultUniformBuffer",SHO_GPU168(3,sceGxmReserveFragmentDefaultUniformBuffer(__VA_ARGS__)))
#define sceGxmDraw(...) FRAME_DIAG_CALL("sceGxmDraw",SHO_GPU168(4,sceGxmDraw(__VA_ARGS__)))
#if SHO_FRAME_DIAG
#define sceGxmFinish(...) FRAME_DIAG_CALL("sceGxmFinish",sceGxmFinish(__VA_ARGS__))
/* Per-uniform timers overwhelmed the vertex/fragment uniform functions.
 * Their enclosing function scopes provide the complete aggregate instead. */
#endif
static inline void gpu168_report(uint64_t frame){
 static const char *names[5]={"begin","end","vertex_uniform","fragment_uniform","draw"};
 for(unsigned i=0;i<5;i++)fprintf(stderr,"PERF GPUAPI168 frame=%llu api=%s calls=%llu wall_ms=%.3f max_ms=%.3f CPU1_only=1 nested_worker=1 GPU_timestamp=0\n",
  (unsigned long long)frame,names[i],(unsigned long long)gpu168.calls[i],gpu168.us[i]/1000.,gpu168.max_us[i]/1000.);
 memset(&gpu168,0,sizeof gpu168);
}
#endif
