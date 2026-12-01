/* Claude 193: native heap accounting (diagnostic build only, SHO_HEAPTRACK=1).
 *
 * Question: who holds the ~122 MiB of the 128 MiB newlib heap, and what grows
 * from one location transition to the next (c92: realloc of 1 MiB failed at
 * TO_HO with about 4 MiB left)?
 *
 * The link wraps malloc, free, calloc, realloc, memalign, posix_memalign and
 * aligned_alloc (-Wl,--wrap=...). Every live block is kept in an open-address
 * table (pointer, size, call site = return address into our code). Per call
 * site: live bytes and blocks, peak live bytes, allocation count. Allocations
 * made inside libc itself (stdio buffers and the like) do not pass the
 * wrappers; they appear as "untracked" = mallinfo in-use minus tracked.
 * Tables are static (outside the heap). Nothing about the allocations
 * themselves changes.
 *
 * sho_heap_report(tag) logs mallinfo, totals and the top call sites by live
 * bytes, plus the runtime address of sho_heap_report so the report can be
 * symbolised against sho_native.elf offline. */
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>

void *__real_malloc(size_t);void __real_free(void *);void *__real_calloc(size_t,size_t);
void *__real_realloc(void *,size_t);void *__real_memalign(size_t,size_t);
int __real_posix_memalign(void **,size_t,size_t);void *__real_aligned_alloc(size_t,size_t);

#define HT_BLOCKS (1u<<18)      /* live blocks, open addressing */
#define HT_SITES  4096u
typedef struct {uintptr_t p;uint32_t size;uint16_t site;} ht_block;
typedef struct {uintptr_t ra;uint64_t live,peak,allocs;uint32_t blocks;} ht_site;
static ht_block blocks[HT_BLOCKS];
static ht_site sites[HT_SITES];static unsigned nsites;
static uint64_t tracked,tracked_peak,overflow;
static volatile int lock;
/* Not a pure spin: a lower-priority holder on the same core must get to run.
 * No libc call inside (malloc would recurse into the wrappers). */
static void ht_lock(void){for(unsigned spins=0;__sync_lock_test_and_set(&lock,1);spins++)if(spins>64)sceKernelDelayThread(50);}
static void ht_unlock(void){__sync_lock_release(&lock);}
static unsigned ht_hash(uintptr_t p){return (unsigned)((p>>3)*2654435761u)&(HT_BLOCKS-1);}
static unsigned ht_site_of(uintptr_t ra){
 unsigned h=(unsigned)((ra>>1)*2654435761u)%HT_SITES;
 for(unsigned i=0;i<HT_SITES;i++){unsigned k=(h+i)%HT_SITES;
  if(sites[k].ra==ra)return k;
  if(!sites[k].ra){sites[k].ra=ra;nsites++;return k;}
 }
 return 0;   /* full: lumped into slot 0 */
}
static void ht_add(void *p,size_t size,uintptr_t ra){
 if(!p)return;
 ht_lock();
 unsigned s=ht_site_of(ra);
 unsigned h=ht_hash((uintptr_t)p);
 for(unsigned i=0;i<HT_BLOCKS;i++){ht_block *b=&blocks[(h+i)&(HT_BLOCKS-1)];
  if(!b->p||b->p==1){b->p=(uintptr_t)p;b->size=(uint32_t)size;b->site=(uint16_t)s;
   sites[s].live+=size;sites[s].blocks++;sites[s].allocs++;if(sites[s].live>sites[s].peak)sites[s].peak=sites[s].live;
   tracked+=size;if(tracked>tracked_peak)tracked_peak=tracked;ht_unlock();return;}
 }
 overflow++;ht_unlock();
}
static void ht_remove(void *p){
 if(!p)return;
 ht_lock();
 unsigned h=ht_hash((uintptr_t)p);
 for(unsigned i=0;i<HT_BLOCKS;i++){ht_block *b=&blocks[(h+i)&(HT_BLOCKS-1)];
  if(!b->p)break;
  if(b->p==(uintptr_t)p){ht_site *s=&sites[b->site];s->live-=b->size;s->blocks--;tracked-=b->size;b->p=1;/* tombstone */break;}
 }
 ht_unlock();
}
#define RA ((uintptr_t)__builtin_return_address(0))
/* vrw7f: a report every 5 s by the clock and at the first failed allocations */
void sho_heap_report(const char *tag);
static uint64_t ht_last;static unsigned ht_failed;
static void ht_tick(void *p,size_t n){
 const uint64_t now=sceKernelGetProcessTimeWide();
 if(!p&&n&&ht_failed<4){ht_failed++;ht_last=now;fprintf(stderr,"HEAP193 FAILED size=%u\n",(unsigned)n);sho_heap_report("fail");return;}
 if(now-ht_last>=5000000u){ht_last=now;sho_heap_report("tick");}
}
void *__wrap_malloc(size_t n){void *p=__real_malloc(n);ht_add(p,n,RA);ht_tick(p,n);return p;}
void __wrap_free(void *p){ht_remove(p);__real_free(p);}
void *__wrap_calloc(size_t a,size_t b){void *p=__real_calloc(a,b);ht_add(p,a*b,RA);return p;}
void *__wrap_realloc(void *old,size_t n){
 uintptr_t ra=RA;void *p=__real_realloc(old,n);
 if(p||!n){ht_remove(old);ht_add(p,n,ra);}   /* on failure the old block stays */
 ht_tick(p,n);
 return p;
}
void *__wrap_memalign(size_t a,size_t n){void *p=__real_memalign(a,n);ht_add(p,n,RA);return p;}
void *__wrap_aligned_alloc(size_t a,size_t n){void *p=__real_aligned_alloc(a,n);ht_add(p,n,RA);return p;}
int __wrap_posix_memalign(void **out,size_t a,size_t n){int r=__real_posix_memalign(out,a,n);if(!r)ht_add(*out,n,RA);return r;}

void sho_heap_report(const char *tag){
 /* Snapshot under the lock, print after it: fprintf may allocate. */
 static ht_site top_sites[40];static unsigned order[HT_SITES];
 struct mallinfo m=mallinfo();
 ht_lock();
 unsigned n=0;for(unsigned k=0;k<HT_SITES;k++)if(sites[k].ra&&sites[k].live)order[n++]=k;
 unsigned top=n<40?n:40;
 for(unsigned i=0;i<top;i++){unsigned best=i;for(unsigned j=i+1;j<n;j++)if(sites[order[j]].live>sites[order[best]].live)best=j;unsigned t=order[i];order[i]=order[best];order[best]=t;top_sites[i]=sites[order[i]];}
 const uint64_t t_now=tracked,t_peak=tracked_peak,ovf=overflow;const unsigned ns=nsites;
 ht_unlock();
 fprintf(stderr,"HEAP193 tag=%s arena=%u in_use=%u free_in_arena=%u mmap=%u tracked=%llu tracked_peak=%llu untracked=%lld sites=%u live_sites=%u overflow=%llu self=%p\n",
  tag,(unsigned)m.arena,(unsigned)m.uordblks,(unsigned)m.fordblks,(unsigned)m.hblkhd,(unsigned long long)t_now,(unsigned long long)t_peak,
  (long long)m.uordblks-(long long)t_now,ns,n,(unsigned long long)ovf,(void *)sho_heap_report);
 for(unsigned i=0;i<top;i++){const ht_site *st=&top_sites[i];
  fprintf(stderr,"HEAP193 tag=%s site=%08X live=%llu blocks=%u peak=%llu allocs=%llu\n",tag,(unsigned)st->ra,(unsigned long long)st->live,st->blocks,(unsigned long long)st->peak,(unsigned long long)st->allocs);
 }
 fflush(stderr);
}
