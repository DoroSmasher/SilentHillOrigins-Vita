/* Compiled inside actual memory runtime, under the existing guest token.
 * One eligibility test + one access. Refusal does not call the slow runtime. */
#include "local87.h"
#include <psprecomp/vfpu.h>
static inline __attribute__((always_inline)) uint8_t *sho_address87(uint32_t address,
 unsigned bytes,int write,uint64_t **table,uint32_t *offset){
 if(!(write?sho_mem_write_ok:sho_mem_read_ok))return NULL;
 const uint32_t a=address&PSP_ADDR_MASK,mo=a-g_module_base;
 if(mo<g_module_size){
  if(g_module_size<bytes||mo>g_module_size-bytes||!g_module||(write&&!g_module_write))return NULL;
  if(write){*table=g_module_write;*offset=mo;}
  return g_module+mo;
 }
 if(g_module_size&&a<g_module_base&&g_module_base-a<bytes)return NULL;
 const uint32_t off=a-PSP_RAM_BASE;
 if(off>PSP_RAM_SIZE-bytes||!psp_mem.ram)return NULL;
 if(write){*table=g_ram_write;*offset=off;}
 return psp_mem.ram+off;
}
uint64_t sho_read32_87(uint32_t address){
 uint8_t *p=sho_address87(address,4,0,NULL,NULL);if(!p)return 0;
 uint32_t value;memcpy(&value,p,4);return (UINT64_C(1)<<32)|value;
}
uint64_t sho_read16_87(uint32_t address){
 uint8_t *p=sho_address87(address,2,0,NULL,NULL);if(!p)return 0;
 uint16_t value;memcpy(&value,p,2);return (UINT64_C(1)<<32)|value;
}
static inline __attribute__((always_inline)) void sho_stamp87(uint64_t *table,uint32_t off,unsigned bytes){
 const uint64_t serial=g_write_serial;g_write_pending=1u;
 table[off>>WRITE_GRANULE_SHIFT]=serial;
 table[(off+bytes-1u)>>WRITE_GRANULE_SHIFT]=serial;
}
int sho_write32_87(uint32_t address,uint32_t value){
 uint64_t *table;uint32_t off;
 uint8_t *p=sho_address87(address,4,1,&table,&off);if(!p)return 0;
 memcpy(p,&value,4);sho_stamp87(table,off,4);return 1;
}
int sho_write16_87(uint32_t address,uint16_t value){
 uint64_t *table;uint32_t off;
 uint8_t *p=sho_address87(address,2,1,&table,&off);if(!p)return 0;
 memcpy(p,&value,2);sho_stamp87(table,off,2);return 1;
}
int sho_lv_q87(uint32_t vector,uint32_t address){
 uint8_t *p=sho_address87(address&~15u,16,0,NULL,NULL);if(!p)return 0;
 uint32_t bits[4];int indices[4];memcpy(bits,p,sizeof bits);
 psp_vfpu_regs(vector,4,indices);
 for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[indices[i]],bits+i,4);
 return 1;
}
