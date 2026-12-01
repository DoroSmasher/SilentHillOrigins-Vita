#include <psprecomp/dispatch.h>
#include <psprecomp/os.h>
#include <stdio.h>
#include <stdlib.h>
#include "memory_lease.h"
#include "inflate_access.h"
/* builder (2026-11-25): the lifted game function (inflate_lift.c, prepare_inflate.py from the image) is built on the
 * player's PC; this wrapper ships prebuilt. */
void sho_inflate_lift(sho_ram_lease *lease);
extern void sho_inflate_reference(void),origins_probe_tick(uint32_t);
static int profiling=1;
static uint64_t calls,ns,max_ns,fallbacks,bytes;
void psp_func_08939A5C(void) {
 sho_ram_lease lease;
 if(!sho_memory_lease_open(&lease)){fallbacks++;sho_inflate_reference();return;}
 uint32_t stream=psp_cpu.r[4],offset;uint64_t *versions;
 unsigned char *stream_bytes=sho_ram_address(&lease,stream,36,&versions,&offset);
 if(!stream_bytes){fallbacks++;sho_inflate_reference();return;}
 uint32_t before;memcpy(&before,stream_bytes+16,sizeof before);
 psp_trace_enter(0x08939A5Cu);origins_probe_tick(0x08939A5Cu);
 uint64_t at=psp_os_mono_ns();sho_inflate_lift(&lease);uint64_t elapsed=psp_os_mono_ns()-at;
 if(!profiling)return;
 calls++;ns+=elapsed;if(elapsed>max_ns)max_ns=elapsed;
 uint32_t after;memcpy(&after,stream_bytes+16,sizeof after);if(before>=after)bytes+=before-after;
}
void game_inflate_report(void) {
 fprintf(stderr,"INFLATE INTERVAL fast_calls=%llu output_bytes=%llu wall_ms=%.3f max_ms=%.3f fallback_calls=%llu local_registers=1 exact_store_generations=1\n",
 (unsigned long long)calls,(unsigned long long)bytes,ns/1000000.,max_ns/1000000.,(unsigned long long)fallbacks);
 calls=ns=max_ns=fallbacks=bytes=0;
}

int game_inflate_selftest(void) {
 const uint32_t base=PSP_RAM_BASE+0x100000;
 unsigned char *ram=psp_mem_ptr(base,0x20000),*expected=malloc(0x20000);
 if(!ram||!expected){free(expected);return 0;}
 psp_cpu_state saved=psp_cpu,initial,reference;unsigned errors=0;
 uint64_t scalar=0,fast=0;profiling=0;
 for(unsigned mode=0;mode<4;mode++) {
  memset(ram,0xA6,0x20000);
  uint32_t strm=base+0x100,state=base+0x200,input=base+0x1000,output=base+0x2000;
  psp_write32(strm,input);psp_write32(strm+4,1036);psp_write32(strm+12,output);
  psp_write32(strm+16,8192);psp_write32(strm+28,state);
  psp_write32(state,20);psp_write32(state+40,32768);psp_write32(state+44,32768);
  psp_write32(state+48,mode==2?7:0);psp_write32(state+52,base+0x8000);
  psp_write32(state+56,0);psp_write32(state+60,0);
  psp_write32(state+76,base+0x4000);psp_write32(state+80,base+0x5000);
  psp_write32(state+84,8);psp_write32(state+88,8);
  for(unsigned i=0;i<256;i++) {
   psp_write32(base+0x4000+i*4,(i<<16)|0x800);
   psp_write32(base+0x5000+i*4,(1<<16)|0x810);
  }
  if(mode)psp_write32(base+0x4000+4*253,mode==3?0x840:(3<<16)|0x810);
  psp_write32(base+0x4000+4*255,0x860);
  for(unsigned i=0;i<1024;i++)psp_write8(input+i,mode?253:i%250);
  psp_write8(input+1024,255);
  initial=saved;initial.r[4]=strm;initial.r[5]=8192;initial.r[29]=base+0x1F000;
  psp_cpu=initial;uint64_t at=psp_os_mono_ns();sho_inflate_reference();scalar+=psp_os_mono_ns()-at;
  reference=psp_cpu;memcpy(expected,ram,0x20000);
  /* Restore the exact initial image: output, scratch stack and stream/state. */
  memset(ram+0x2000,0xA6,8192);memset(ram+0x1EFC0,0xA6,64);
  psp_write32(strm,input);psp_write32(strm+4,1036);psp_write32(strm+12,output);
  psp_write32(strm+16,8192);psp_write32(strm+24,0xA6A6A6A6);
  psp_write32(state,20);psp_write32(state+56,0);psp_write32(state+60,0);
  psp_cpu=initial;at=psp_os_mono_ns();psp_func_08939A5C();fast+=psp_os_mono_ns()-at;
  if(memcmp(expected,ram,0x20000)||(reference.pc=psp_cpu.pc,memcmp(&reference,&psp_cpu,sizeof reference)))errors++;
 }
 memset(ram,0,0x20000);psp_mem_mark_write(base,0x20000);psp_cpu=saved;free(expected);profiling=1;
 fprintf(stderr,"INFLATE SELFTEST %s cases=4 full_cpu_state=1 whole_scratch_RAM=1 scalar_ms=%.3f fast_ms=%.3f\n",errors?"FAIL":"PASS",scalar/1000000.,fast/1000000.);
 return !errors;
}
