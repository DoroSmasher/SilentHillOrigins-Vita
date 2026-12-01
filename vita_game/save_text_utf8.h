/* AppUtil slot text is UTF-8 on the wire, including on Russian consoles.
 * Some VitaSDK headers type these byte arrays as SceWChar16; keep their ABI
 * sizes, but never convert the strings to UTF-16 at this boundary. */
#ifndef SHO_SAVE_TEXT_UTF8_H
#define SHO_SAVE_TEXT_UTF8_H
#include <stddef.h>
#include <string.h>
static inline void sho_save_text_utf8(void *buffer,size_t capacity,const char *text){
 char *out=buffer;size_t at=0;
 if(!capacity)return;
 while(*text){
  const unsigned char *p=(const unsigned char*)text;
  unsigned n=*p<0x80?1:*p>=0xc2&&*p<=0xdf?2:*p>=0xe0&&*p<=0xef?3:*p>=0xf0&&*p<=0xf4?4:0;
  unsigned valid=n;
  for(unsigned i=1;i<n;i++)if((p[i]&0xc0)!=0x80){valid=0;break;}
  if(valid&&n==3&&((*p==0xe0&&p[1]<0xa0)||(*p==0xed&&p[1]>=0xa0)))valid=0;
  if(valid&&n==4&&((*p==0xf0&&p[1]<0x90)||(*p==0xf4&&p[1]>=0x90)))valid=0;
  if(!valid){if(at+3>=capacity)break;memcpy(out+at,"\xef\xbf\xbd",3);at+=3;text++;}
  else{if(at+n>=capacity)break;memcpy(out+at,text,n);at+=n;text+=n;}
 }
 out[at]=0;
}
#endif
