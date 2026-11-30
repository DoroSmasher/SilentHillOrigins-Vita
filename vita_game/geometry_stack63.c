#include "inflate_access.h"
#include "write_granule.h"

static uint64_t fast63,fallback63;
int sho_geometry_slide63(void){
 sho_ram_lease lease;uint64_t *versions;uint32_t off;
 if(!sho_memory_lease_open(&lease)){fallback63++;return 0;}
 unsigned char *p=sho_ram_address(&lease,psp_cpu.r[29],60,&versions,&off);
 if(!p||!versions){fallback63++;return 0;}
 /* Original order: four words 16->0, four words 32->16, 52->48, 56->52.
    Snapshot before the overlapping move. All writes have independent stamps,
    exactly as the ten scalar instructions, including serial rollover. */
 uint32_t v[8],a,b;memcpy(v,p+16,sizeof v);memcpy(&a,p+52,4);memcpy(&b,p+56,4);
 memcpy(p,v,sizeof v);memcpy(p+48,&a,4);memcpy(p+52,&b,4);
 static const unsigned destinations[10]={0,4,8,12,16,20,24,28,48,52};
 for(unsigned k=0;k<10;k++){
  const uint64_t stamp=*lease.serial;g_write_pending=1u;
  const uint32_t n=off+destinations[k];
  versions[n>>SHO_WRITE_GRANULE_SHIFT]=stamp;versions[(n+3)>>SHO_WRITE_GRANULE_SHIFT]=stamp;
 }
 memcpy(psp_cpu.f+12,v+4,16);
 psp_cpu.r[4]=b;psp_cpu.r[5]=v[7];psp_cpu.r[6]=v[4];psp_cpu.r[7]=v[5];psp_cpu.r[8]=v[6];
 fast63++;return 1;
}
void sho_geometry_slide63_counts(unsigned long long out[2]){
 out[0]=fast63;out[1]=fallback63;fast63=fallback63=0;
}

/* 00.85 explicit ABI. Keep the old implementation intact for the control
 * path. No GPR is read or written here. FPU lanes and ten RAM write versions
 * retain the original semantics; output is untouched on refusal. */
int sho_geometry_slide85(uint32_t address,uint32_t output[5]){
 sho_ram_lease lease;uint64_t *versions;uint32_t off;
 if(!sho_memory_lease_open(&lease)){fallback63++;return 0;}
 unsigned char *p=sho_ram_address(&lease,address,60,&versions,&off);
 if(!p||!versions){fallback63++;return 0;}
 uint32_t v[8],a,b;memcpy(v,p+16,sizeof v);memcpy(&a,p+52,4);memcpy(&b,p+56,4);
 memcpy(p,v,sizeof v);memcpy(p+48,&a,4);memcpy(p+52,&b,4);
 static const unsigned destinations[10]={0,4,8,12,16,20,24,28,48,52};
 for(unsigned k=0;k<10;k++){
  const uint64_t stamp=*lease.serial;g_write_pending=1u;
  const uint32_t n=off+destinations[k];
  versions[n>>SHO_WRITE_GRANULE_SHIFT]=stamp;versions[(n+3)>>SHO_WRITE_GRANULE_SHIFT]=stamp;
 }
 memcpy(psp_cpu.f+12,v+4,16);
 output[0]=b;output[1]=v[7];output[2]=v[4];output[3]=v[5];output[4]=v[6];
 fast63++;return 1;
}
