/* Exercise the actual linked TLS/OS primitives before running any guest code.
   No GXM, audio or guest registers are accessed by these native workers. */
#include <psprecomp/os.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static PSP_THREAD_LOCAL uint32_t probe;
#define TOKEN_WORKERS 6u
#define TOKEN_TURNS 1800u
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
#define TOKEN_BACKEND "Vita-lw-condition"
#else
#define TOKEN_BACKEND "desktop-reference"
#endif
static struct {
    psp_os_mutex mutex;
    psp_os_cond condition;
    unsigned ready,turn,abort,finished,errors;
    uint64_t deadline;
} ring={.mutex=PSP_OS_MUTEX_INIT,.condition=PSP_OS_COND_INIT};

static void token_worker(void *arg) {
    unsigned me=(unsigned)(uintptr_t)arg;
    psp_os_lock(&ring.mutex);
    ++ring.ready;psp_os_cond_broadcast(&ring.condition);
    while(!ring.abort&&ring.turn<TOKEN_TURNS) {
        while(!ring.abort&&ring.turn<TOKEN_TURNS&&
              (ring.ready!=TOKEN_WORKERS||ring.turn%TOKEN_WORKERS!=me)) {
            /* Mixed timed and infinite waits exercise the same broadcast
               pattern as main's drain and the guest run-token waiters. */
            if(me&1) {
                if(psp_os_cond_wait_until(&ring.condition,&ring.mutex,ring.deadline)) {
                    ring.abort=1;++ring.errors;psp_os_cond_broadcast(&ring.condition);
                }
            } else psp_os_cond_wait(&ring.condition,&ring.mutex);
        }
        if(ring.abort||ring.turn==TOKEN_TURNS)break;
        ++ring.turn;psp_os_cond_broadcast(&ring.condition);
    }
    ++ring.finished;psp_os_cond_broadcast(&ring.condition);
    psp_os_unlock(&ring.mutex);
}

static int token_selftest(void) {
    psp_os_thread threads[TOKEN_WORKERS];unsigned started=0;
    uint64_t begin=psp_os_mono_ns();ring.deadline=begin+10000000000ull;
    for(unsigned i=0;i<TOKEN_WORKERS;++i) {
        int rc=psp_os_thread_start(&threads[i],token_worker,(void*)(uintptr_t)i,128*1024);
        if(rc){fprintf(stderr,"TOKEN SELFTEST create=%u rc=%d\n",i,rc);break;}
        ++started;
    }
    psp_os_lock(&ring.mutex);
    if(started!=TOKEN_WORKERS){ring.abort=1;++ring.errors;psp_os_cond_broadcast(&ring.condition);}
    while(ring.finished<started) {
        if(psp_os_cond_wait_until(&ring.condition,&ring.mutex,ring.deadline)) {
            ring.abort=1;psp_os_cond_broadcast(&ring.condition);break;
        }
    }
    int passed=started==TOKEN_WORKERS&&!ring.errors&&ring.turn==TOKEN_TURNS&&ring.finished==started;
    fprintf(stderr,"TOKEN SELFTEST %s workers=%u turns=%u/%u finished=%u errors=%u elapsed_ms=%.3f backend=%s\n",
        passed?"PASS":"FAIL",started,ring.turn,TOKEN_TURNS,ring.finished,ring.errors,(psp_os_mono_ns()-begin)/1e6,TOKEN_BACKEND);
    fflush(stderr);psp_os_unlock(&ring.mutex);
    /* A failing preflight terminates the process through game_fatal. Do not
       join a waiter that may itself be stuck in the OS being tested. */
    if(!passed)return -1;
    for(unsigned i=0;i<started;++i)psp_os_thread_join(&threads[i]);
    return 0;
}
static struct {
    psp_os_mutex mutex;
    psp_os_cond condition;
    unsigned ready,go;
    uint32_t *address[2];
    unsigned errors[2];
} test={.mutex=PSP_OS_MUTEX_INIT,.condition=PSP_OS_COND_INIT};

static void worker(void *arg) {
    unsigned index=(unsigned)(uintptr_t)arg;
    uint32_t expected=0xC0FFEE00u+index;
    probe=expected;
    psp_os_lock(&test.mutex);
    test.address[index]=&probe;
    ++test.ready;psp_os_cond_broadcast(&test.condition);
    uint64_t deadline=psp_os_mono_ns()+5000000000ull;
    while(!test.go) {
        if(psp_os_cond_wait_until(&test.condition,&test.mutex,deadline)) {
            ++test.errors[index];break;
        }
    }
    psp_os_unlock(&test.mutex);
    for(unsigned i=0;i<64;++i) {
        if(probe!=expected)++test.errors[index];
        probe=expected;
        psp_os_sleep_until_ns(psp_os_mono_ns()+1000000ull);
        if(probe!=expected)++test.errors[index];
    }
}

int game_thread_selftest(void) {
    psp_os_thread threads[2];unsigned started=0;
    probe=0xABCD1234u;
    for(unsigned i=0;i<2;++i) {
        int rc=psp_os_thread_start(&threads[i],worker,(void*)(uintptr_t)i,128*1024);
        if(rc){fprintf(stderr,"THREAD SELFTEST create=%u rc=%d\n",i,rc);break;}
        ++started;
    }
    psp_os_lock(&test.mutex);
    uint64_t deadline=psp_os_mono_ns()+5000000000ull;
    int timed_out=0;
    while(test.ready<started) {
        if(psp_os_cond_wait_until(&test.condition,&test.mutex,deadline)){timed_out=1;break;}
    }
    int isolated=started==2&&!timed_out&&test.ready==2&&test.address[0]&&test.address[1]&&
        test.address[0]!=test.address[1]&&test.address[0]!=&probe&&test.address[1]!=&probe;
    test.go=1;psp_os_cond_broadcast(&test.condition);psp_os_unlock(&test.mutex);
    for(unsigned i=0;i<started;++i)psp_os_thread_join(&threads[i]);
    int passed=isolated&&probe==0xABCD1234u&&!test.errors[0]&&!test.errors[1];
    /* The timed wait path must distinguish a real timeout from a signal. */
    psp_os_lock(&test.mutex);
    int timeout=psp_os_cond_wait_until(&test.condition,&test.mutex,psp_os_mono_ns()+2000000ull);
    psp_os_unlock(&test.mutex);
    passed=passed&&timeout;
    fprintf(stderr,"THREAD SELFTEST %s workers=%u isolated=%d main=%p worker0=%p worker1=%p errors=%u/%u timeout=%d\n",
        passed?"PASS":"FAIL",started,isolated,(void*)&probe,(void*)test.address[0],(void*)test.address[1],
        test.errors[0],test.errors[1],timeout);fflush(stderr);
    return passed?token_selftest():-1;
}
