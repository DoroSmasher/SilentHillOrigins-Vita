/* Native host primitives. Guest scheduling remains serialized by run-token. */
#include <psprecomp/os.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/error.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <sys/file.h>
#include <stdio.h>
#include "watch.h"

/* A failed host lock cannot be handled by taking the scheduler's same lock.
   Record its real error and terminate instead of continuing without exclusion. */
static void checked(int rc,const char *operation) {
    if(!rc)return;
    fprintf(stderr,"HOST OS FATAL operation=%s rc=%d native_tid=%08X\n",
            operation,rc,(unsigned)sceKernelGetThreadId());fflush(stderr);
    sceKernelExitProcess(2);abort();
}

/* Savedata belongs exclusively to this app's private vfs. Vita newlib has no
   flock implementation. Preserve the runtime's nonblocking single-process
   exclusion; this is not a general filesystem lock for unrelated apps. */
int flock(int fd,int operation) {
    static pthread_mutex_t card=PTHREAD_MUTEX_INITIALIZER;
    if(fd<0){errno=EBADF;return -1;}
    int rc;
    if(operation&LOCK_UN)rc=pthread_mutex_unlock(&card);
    else if(operation&(LOCK_EX|LOCK_SH))rc=(operation&LOCK_NB)?pthread_mutex_trylock(&card):pthread_mutex_lock(&card);
    else{errno=EINVAL;return -1;}
    if(rc){errno=rc==EBUSY?EWOULDBLOCK:rc;return -1;}return 0;
}

uint64_t psp_os_mono_ns(void) { return sceKernelGetProcessTimeWide()*1000ull; }
/* Claude 157: the same clock in its native microseconds (psp_os_mono_ns()/1000). */
uint64_t sho_mono_us(void) { return sceKernelGetProcessTimeWide(); }
void psp_os_sleep_until_ns(uint64_t deadline) {
    uint64_t now=psp_os_mono_ns();
    if(deadline>now) sceKernelDelayThread((unsigned)((deadline-now+999)/1000));
}
/* Claude 150: lightweight host mutexes and conditions. The kernel mutex used
 * before cost two system calls per lock/unlock; psp_sched_tick takes one at
 * the end of every firmware call (and psp_ktimer_tick may take it again), and
 * on the device the scheduler phase alone was ~6.4 ms of every frame. An
 * uncontended SceKernelLwMutex lock/unlock stays in user space; a contended
 * one and every wait go to the kernel as before. Same contract: not
 * recursive, created on first use, a condition is bound to the one mutex it
 * is waited with.
 *
 * os.h keeps its layout ({int uid} / {int uid, mutex_uid}): uid holds 1 + an
 * index into the static work-area pools below, 0 = not created yet, -1 =
 * being created by another thread. The runtime has four host mutexes and
 * three conditions (scheduler, utility bridge, startup selftest). */
#define LW150_MAX 32
static SceKernelLwMutexWork lw150_mutex[LW150_MAX] __attribute__((aligned(8)));
static SceKernelLwCondWork lw150_cond[LW150_MAX] __attribute__((aligned(8)));
static int lw150_mutexes, lw150_conds;
static int lw150_claim(int *slot,int *count,int is_cond,SceKernelLwMutexWork *bound) {
    int id=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
    if(id>0)return id;
    int empty=0;
    if(!id&&__atomic_compare_exchange_n(slot,&empty,-1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        const int k=__atomic_fetch_add(count,1,__ATOMIC_ACQ_REL);
        if(k>=LW150_MAX)checked(EINVAL,is_cond?"lwcond_pool":"lwmutex_pool");
        const int rc=is_cond?sceKernelCreateLwCond(&lw150_cond[k],"sho_host_lwcond",0,bound,NULL)
                            :sceKernelCreateLwMutex(&lw150_mutex[k],"sho_host_lwmutex",0,0,NULL);
        if(rc<0)checked(rc,is_cond?"create_lwcond":"create_lwmutex");
        __atomic_store_n(slot,k+1,__ATOMIC_RELEASE);
        return k+1;
    }
    while((id=__atomic_load_n(slot,__ATOMIC_ACQUIRE))<=0)sceKernelDelayThread(100);
    return id;
}
static SceKernelLwMutexWork *mutex_work(psp_os_mutex *m) {
    return &lw150_mutex[lw150_claim(&m->uid,&lw150_mutexes,0,NULL)-1];
}
/* Wait and predicate checks share this mutex. The kernel atomically releases
 * it while registering the waiter, then reacquires it before returning.
 * Binding a condition to another mutex is a programming error. */
static SceKernelLwCondWork *condition_work(psp_os_cond *c,psp_os_mutex *m) {
    SceKernelLwMutexWork *mw=mutex_work(m);
    const int muid=__atomic_load_n(&m->uid,__ATOMIC_ACQUIRE);
    if(__atomic_load_n(&c->uid,__ATOMIC_ACQUIRE)<=0) {
        const int id=lw150_claim(&c->uid,&lw150_conds,1,mw);
        if(!c->mutex_uid)c->mutex_uid=muid;
        (void)id;
    }
    if(c->mutex_uid!=muid)checked(EINVAL,"condition_mutex_binding");
    return &lw150_cond[c->uid-1];
}
void psp_os_lock(psp_os_mutex *m) { game_watch_note(SHO_W_MUTEX,(uint32_t)(uintptr_t)m,0);checked(sceKernelLockLwMutex(mutex_work(m),1,NULL),"mutex_lock");game_watch_note(SHO_W_MUTEX_DONE,(uint32_t)(uintptr_t)m,0); }
void psp_os_unlock(psp_os_mutex *m) { checked(sceKernelUnlockLwMutex(mutex_work(m),1),"mutex_unlock"); }
void psp_os_cond_wait(psp_os_cond *c,psp_os_mutex *m) {
    SceKernelLwCondWork *w=condition_work(c,m);
    game_watch_note(SHO_W_COND,(uint32_t)(uintptr_t)c,0);
    checked(sceKernelWaitLwCond(w,NULL),"cond_wait");
    game_watch_note(SHO_W_COND_DONE,(uint32_t)(uintptr_t)c,0);
}
int psp_os_cond_wait_until(psp_os_cond *c,psp_os_mutex *m,uint64_t deadline) {
    uint64_t now=psp_os_mono_ns(); if(now>=deadline)return 1;
    SceKernelLwCondWork *w=condition_work(c,m);
    /* Native timeout is 32-bit microseconds. Slice long waits without reporting
       an early slice as the caller's deadline or overflowing the kernel API. */
    uint64_t left=(deadline-now+999)/1000;
    unsigned timeout=(unsigned)(left>1000000?1000000:left);
    game_watch_note(SHO_W_COND_TIMED,(uint32_t)(uintptr_t)c,0);
    int rc=sceKernelWaitLwCond(w,&timeout);game_watch_note(SHO_W_COND_TIMED_DONE,(uint32_t)(uintptr_t)c,0);
    if((uint32_t)rc==(uint32_t)SCE_KERNEL_ERROR_WAIT_TIMEOUT)return psp_os_mono_ns()>=deadline;
    checked(rc,"cond_timedwait");return 0;
}
void psp_os_cond_broadcast(psp_os_cond *c) {
    int uid=__atomic_load_n(&c->uid,__ATOMIC_ACQUIRE);
    if(uid>0)checked(sceKernelSignalLwCondAll(&lw150_cond[uid-1]),"cond_broadcast");
}
void psp_os_cond_use_monotonic(psp_os_cond *c) { (void)c; }
#include "thread183.h"
struct start { void (*fn)(void*);void *arg; };
static void *entry(void *p) { struct start s=*(struct start*)p;free(p);checked(sho_thread183_bind("runtime",SHO_AUX183_MASK,1),"affinity183_runtime");s.fn(s.arg);return NULL; }
int psp_os_thread_start(psp_os_thread *t,void(*fn)(void*),void *arg,size_t bytes) {
    struct start *s=malloc(sizeof *s);if(!s)return ENOMEM;*s=(struct start){fn,arg};
    pthread_attr_t a;int rc=pthread_attr_init(&a);if(rc){free(s);return rc;}
    /* A native stack is independent of the guest's PSP stack allocation. */
    rc=pthread_attr_setstacksize(&a,bytes>2*1024*1024?2*1024*1024:bytes);
    if(!rc)rc=pthread_create(t,&a,entry,s);
    checked(pthread_attr_destroy(&a),"attr_destroy");if(rc)free(s);return rc;
}
void psp_os_thread_exit(void) { pthread_exit(NULL); }
void psp_os_thread_join(psp_os_thread *t) { checked(pthread_join(*t,NULL),"thread_join"); }
