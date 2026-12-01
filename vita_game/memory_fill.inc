/* Appended to the Vita copy of the original mem.c, never the desktop runtime.
   Only homogeneous mapped RAM spans are eligible; VRAM remains on the original
   per-byte path until overwrite/coherence semantics can be tested separately. */
#include "memory_fast.h"
int sho_mem_fill_ram(uint32_t address,uint32_t bytes,uint8_t value) {
    uint32_t a=address&PSP_ADDR_MASK;
    if(a<PSP_RAM_BASE||a>=PSP_RAM_BASE+PSP_RAM_SIZE||
       bytes>PSP_RAM_BASE+PSP_RAM_SIZE-a)return -1;
    if(g_module&&a<g_module_base&&bytes>g_module_base-a)return -1;
    /* The scalar path has diagnostic value-watch notifications per byte. */
    if(g_wwatch&&g_warmed&&g_wwatch>=address&&g_wwatch-address<bytes)return -1;
    if(!bytes)return 0;
    void *p=profile_ptr(address,bytes,2);
    if(!p)return -1;
    memset(p,value,bytes);
    psp_mem_mark_write(address,bytes);
    return 0;
}
