#ifndef SHO_THREAD183_H
#define SHO_THREAD183_H
/* Scheduling experiment: reserve CPU1 for render. No priority, guest token,
 * semaphore, ownership or GPU-order change. Bind before doing thread work. */
#ifndef SHO_THREAD183_TEST
#include <psp2/kernel/threadmgr.h>
#endif
#include <stdio.h>
#define SHO_AUX183_MASK (SCE_KERNEL_CPU_MASK_USER_0|SCE_KERNEL_CPU_MASK_USER_2)
static int sho_thread183_bind(const char *name,int mask,int report){
 SceUID tid=sceKernelGetThreadId();
 int before=sceKernelGetThreadCpuAffinityMask(tid);
 int rc=sceKernelChangeThreadCpuAffinityMask(tid,mask);
 int after=sceKernelGetThreadCpuAffinityMask(tid);
 if(report)fprintf(stderr,"THREAD183 bind name=%s tid=%08X before=%X requested=%X actual=%X rc=%08X priority_unchanged=1\n",name,(unsigned)tid,(unsigned)before,(unsigned)mask,(unsigned)after,(unsigned)rc);
 return rc<0?rc:after==mask?0:-1;
}
static SceUID sho_thread183_create(const char *name,SceKernelThreadEntry entry,int priority,SceSize stack,int mask){
 SceUID tid=sceKernelCreateThread(name,entry,priority,stack,0,mask,NULL);
 int actual=tid<0?tid:sceKernelGetThreadCpuAffinityMask(tid);
 fprintf(stderr,"THREAD183 create name=%s tid=%08X requested=%X actual=%X priority_arg=%X\n",name,(unsigned)tid,(unsigned)mask,(unsigned)actual,(unsigned)priority);
 if(tid>=0&&actual!=mask){sceKernelDeleteThread(tid);return actual<0?actual:-1;}
 return tid;
}
#endif
