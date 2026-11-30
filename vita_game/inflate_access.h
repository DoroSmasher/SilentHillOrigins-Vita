#ifndef SHO_INFLATE_ACCESS_H
#define SHO_INFLATE_ACCESS_H
#include <psprecomp/recomp_rt.h>
#include <string.h>
#include "memory_lease.h"
#include "write_granule.h"
static inline unsigned char *sho_ram_address(sho_ram_lease *l,uint32_t address,unsigned width,uint64_t **versions,uint32_t *offset) {
 uint32_t a=address&PSP_ADDR_MASK;
 if(l->module && a>=l->module_base && a-l->module_base<l->module_size) {
  uint32_t n=a-l->module_base;if(width>l->module_size-n)return NULL;
  *versions=l->module_versions;*offset=n;return l->module+n;
 }
 uint32_t n=a-PSP_RAM_BASE;
 if(n>PSP_RAM_SIZE-width)return NULL;
 /* A scalar access starting before the separately backed executable cannot
    cross into it on the direct path. */
 if(l->module && a<l->module_base && width>l->module_base-a)return NULL;
 *versions=l->ram_versions;*offset=n;return l->ram+n;
}
static inline void sho_sync_regs(const uint32_t *r,uint32_t pc){memcpy(psp_cpu.r,r,32*sizeof *r);psp_cpu.pc=pc;}
#define SHO_READ(B,T) \
static inline T sho_read##B(sho_ram_lease *l,const uint32_t *r,uint32_t pc,uint32_t a) { \
 uint64_t *versions;uint32_t offset;T value;unsigned char *p=sho_ram_address(l,a,sizeof value,&versions,&offset); \
 if(!p){sho_sync_regs(r,pc);return psp_read##B(a);}memcpy(&value,p,sizeof value);return value; }
#define SHO_WRITE(B,T) \
static inline void sho_write##B(sho_ram_lease *l,const uint32_t *r,uint32_t pc,uint32_t a,T v) { \
 uint64_t *versions;uint32_t offset;unsigned char *p=sho_ram_address(l,a,sizeof v,&versions,&offset); \
 if(!p){sho_sync_regs(r,pc);psp_write##B(a,v);return;} \
 memcpy(p,&v,sizeof v);const uint64_t stamp=*l->serial;g_write_pending=1u; \
 versions[offset>>SHO_WRITE_GRANULE_SHIFT]=stamp;versions[(offset+sizeof v-1)>>SHO_WRITE_GRANULE_SHIFT]=stamp; }
SHO_READ(8,uint8_t) SHO_READ(16,uint16_t) SHO_READ(32,uint32_t)
SHO_WRITE(8,uint8_t) SHO_WRITE(16,uint16_t) SHO_WRITE(32,uint32_t)
#undef SHO_READ
#undef SHO_WRITE
#endif
