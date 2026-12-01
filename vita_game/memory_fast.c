#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/os.h>
#include "sho_funcs.h"
#include "memory_fast.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern void origins_probe_tick(uint32_t pc);
static int profile_enabled=1;
static struct {uint64_t calls,bytes,ns,max_ns,fallback_calls,fallback_bytes,fallback_ns;
    uint32_t max_bytes,max_destination,max_caller;} profile;
static unsigned first_reports;

void psp_func_088FDBEC(void) {
    uint32_t destination=r_a0,n=r_a2,caller=r_ra;
    uint8_t value=(uint8_t)r_a1;
    uint64_t start=psp_os_mono_ns();
    int fast=sho_mem_fill_ram(destination,n,value)==0;
    if(fast) {
        PSP_ENTER(0x088FDBECu);
        PSP_MARK(0x088FDBECu);origins_probe_tick(0x088FDBECu);
        /* Full observable integer register result of the 13-instruction
           recovered function, including the zero-length case and wraparound. */
        r_t0=destination+n;r_t1=0;r_a2=UINT32_MAX;r_a3=UINT32_MAX;
        r_v0=destination;psp_cpu.pc=0x088FDC1Cu;
    } else sho_memset_reference();
    uint64_t elapsed=psp_os_mono_ns()-start;
    if(!profile_enabled)return;
    if(fast) {
        profile.calls++;profile.bytes+=n;profile.ns+=elapsed;
        if(elapsed>=profile.max_ns){profile.max_ns=elapsed;profile.max_bytes=n;
            profile.max_destination=destination;profile.max_caller=caller;}
    } else {profile.fallback_calls++;profile.fallback_bytes+=n;profile.fallback_ns+=elapsed;}
    if(first_reports++<8)fprintf(stderr,"MEMFILL CALL fast=%d destination=%08X bytes=%u caller=%08X elapsed_ms=%.3f\n",
        fast,destination,n,caller,elapsed/1000000.);
}
void game_memory_report(void) {
    fprintf(stderr,"MEMFILL INTERVAL fast_calls=%llu bytes=%llu wall_ms=%.3f max_ms=%.3f max_bytes=%u destination=%08X caller=%08X fallback_calls=%llu fallback_bytes=%llu fallback_ms=%.3f RAM_only=1\n",
        (unsigned long long)profile.calls,(unsigned long long)profile.bytes,profile.ns/1000000.,
        profile.max_ns/1000000.,profile.max_bytes,profile.max_destination,profile.max_caller,
        (unsigned long long)profile.fallback_calls,(unsigned long long)profile.fallback_bytes,profile.fallback_ns/1000000.);
    memset(&profile,0,sizeof profile);
}
int game_memory_selftest(void) {
    const uint32_t address=PSP_RAM_BASE+0x100000;
    unsigned char *p=psp_mem_ptr(address,8192),*expected=malloc(8192);
    if(!p||!expected){free(expected);return 0;}
    psp_cpu_state saved=psp_cpu,initial=saved,reference;
    const unsigned sizes[]={0,1,2,63,64,65,127,4096};
    unsigned errors=0;uint64_t scalar_ns=0,fast_ns=0;profile_enabled=0;
    for(unsigned k=0;k<sizeof sizes/sizeof *sizes;k++) {
        for(unsigned r=0;r<32;r++)initial.r[r]=0xABC00000u+r;
        initial.r[0]=0;initial.r[4]=address+7;initial.r[5]=0x12ABu;
        initial.r[6]=sizes[k];initial.pc=0x088FDBECu;
        memset(p,0x35,8192);psp_cpu=initial;
        uint64_t at=psp_os_mono_ns();sho_memset_reference();scalar_ns+=psp_os_mono_ns()-at;
        reference=psp_cpu;memcpy(expected,p,8192);
        memset(p,0x35,8192);psp_cpu=initial;
        at=psp_os_mono_ns();psp_func_088FDBEC();fast_ns+=psp_os_mono_ns()-at;
        if(memcmp(expected,p,8192)||(reference.pc=psp_cpu.pc,memcmp(&reference,&psp_cpu,sizeof reference)))errors++;
    }
    memset(p,0,8192);psp_mem_mark_write(address,8192);psp_cpu=saved;free(expected);profile_enabled=1;
    fprintf(stderr,"MEMFILL SELFTEST %s cases=%u full_cpu_state=1 canaries=1 scalar_ms=%.3f fast_ms=%.3f\n",
        errors?"FAIL":"PASS",(unsigned)(sizeof sizes/sizeof *sizes),scalar_ns/1000000.,fast_ns/1000000.);
    return !errors;
}
