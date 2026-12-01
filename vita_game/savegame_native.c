/* Narrow savedata boundaries: preserve the game's payload format, encode
 * its SavePoint UTF-16 title correctly, and compute its identical CRC in C. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/os.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
void sho_original_narrow_text(void);
void sho_original_pack_save(void);
void sho_original_save_crc(void);
uint32_t sho_savegame_crc32(const void *data,size_t length){
 uint32_t table[256];
 for(unsigned i=0;i<256;i++){
  uint32_t x=i;
  for(unsigned bit=0;bit<8;bit++)x=(x>>1)^((0u-(x&1u))&0xedb88320u);
  table[i]=x;
 }
 const uint8_t *bytes=data;uint32_t crc=0xffffffffu;
 for(size_t i=0;i<length;i++)crc=(crc>>8)^table[(crc^bytes[i])&255u];
 return crc^0xffffffffu;
}
static unsigned append_utf8(char *out,unsigned at,unsigned cap,uint32_t c){
 unsigned n=c<0x80?1:c<0x800?2:c<0x10000?3:4;
 if(at+n>=cap)return at;
 if(n==1)out[at++]=(char)c;
 else{
  out[at++]=(char)((n==2?0xc0:n==3?0xe0:0xf0)|(c>>(6*(n-1))));
  for(unsigned k=n-1;k;k--)out[at++]=(char)(0x80|((c>>(6*(k-1)))&63));
 }
 return at;
}
/* Keep other callers' retail narrow-byte convention. SavePoint's title and
 * the new-slot label both cross the PSP SFO/Vita AppUtil UTF-8 boundary. */
uint32_t sho_savepoint_title_utf8(uint32_t source,uint32_t dest,unsigned cap){
 if(cap>128)cap=128;
 if(!source||!dest||!cap)return 0;
 char text[128];unsigned at=0;
 for(unsigned i=0;i<1024;i++){
  uint32_t c=psp_read16(source+2*i);if(!c)break;
  if(c<10)continue;
  if(c>=0xd800&&c<=0xdbff){
   uint32_t low=psp_read16(source+2*(i+1));
   if(low>=0xdc00&&low<=0xdfff){c=0x10000+((c-0xd800)<<10)+(low-0xdc00);i++;}
   else c=0xfffd;
  }else if(c>=0xdc00&&c<=0xdfff)c=0xfffd;
  unsigned next=append_utf8(text,at,cap,c);if(next==at)break;at=next;
 }
 text[at]=0;psp_mem_write_block(dest,text,at+1);return dest;
}
void psp_func_08916048(void){
 if(psp_cpu.r[31]!=0x088da490u&&psp_cpu.r[31]!=0x088d8e70u){sho_original_narrow_text();return;}
 psp_cpu.r[2]=sho_savepoint_title_utf8(psp_cpu.r[4],psp_cpu.r[5],psp_cpu.r[6]);
}
void psp_func_088D817C(void){
 uint32_t source=psp_cpu.r[4],size=psp_cpu.r[5];
 const void *bytes=size?psp_mem_ptr(source,size):NULL;
 if(size&&!bytes){sho_original_save_crc();return;}
 uint64_t at=psp_os_mono_ns();psp_cpu.r[2]=sho_savegame_crc32(bytes,size);
 fprintf(stderr,"SAVE_TIME checksum_us=%llu bytes=%u native=1\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),size);
}
void psp_func_088F8390(void){
 uint64_t at=psp_os_mono_ns();sho_original_pack_save();
 fprintf(stderr,"SAVE_TIME serialize_wall_us=%llu result_bytes=%u\n",(unsigned long long)((psp_os_mono_ns()-at)/1000u),psp_cpu.r[2]);
}
