/* Native-only stamp allocation. Producer reserves before publication; the
 * consumer owns VRAM exclusively until its completion ticket. Guest RAM fast
 * stores keep their original counter/table path. No consumer modifies or
 * samples g_write_serial while those stores may be running. */
static int (*sho_mem162_read8_hook)(uint32_t,uint8_t*);
void sho_mem162_set_read8(int (*hook)(uint32_t,uint8_t*)){sho_mem162_read8_hook=hook;}
int sho_mem162_read8(uint32_t address,uint8_t *out){
 return (address&PSP_ADDR_MASK)==0x04000780u&&sho_mem162_read8_hook&&
        sho_mem162_read8_hook(address,out);
}
int sho_mem161_ready(void){return psp_mem.vram!=NULL&&!g_module_in_vram;}
uint64_t sho_mem161_reserve(unsigned count){
 if(!count||g_write_serial>UINT64_MAX-count)return 0;
 uint64_t first=g_write_serial+1;g_write_serial+=count;g_write_pending=1u;return first;   /* Fable M2: the next snapshot moves past them */
}
int sho_mem161_vram_mark(uint32_t address,uint32_t bytes,uint64_t stamp){
 uint32_t a=address&PSP_ADDR_MASK;
 if(!bytes)return 0;
 if(!stamp||a<PSP_VRAM_BASE||(uint64_t)a+bytes>(uint64_t)PSP_VRAM_BASE+PSP_VRAM_SIZE)return -1;
 unsigned first=(a-PSP_VRAM_BASE)>>WRITE_GRANULE_SHIFT;
 unsigned last=(a-PSP_VRAM_BASE+bytes-1)>>WRITE_GRANULE_SHIFT;
 for(unsigned i=first;i<=last;i++)g_vram_write[i]=stamp;
 if(g_write_observer&&a<g_write_watch_hi&&(uint64_t)a+bytes>g_write_watch_lo)g_write_observer(a,bytes);
 return 0;
}
