/* W215 desktop-only instrumentation. Never included by the Vita build. */
#ifndef SHO_VERTEX_WRITE_WATCH_H
#define SHO_VERTEX_WRITE_WATCH_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <intrin.h> /* SDK intrinsic declarations must precede the wrappers. */
#endif
void sho_vertex_watch_init(void);
void sho_vertex_watch_begin(void);
void sho_vertex_watch_end(void);
void sho_vertex_watch_mark(uint32_t address,uint32_t bytes);
void sho_vertex_watch_capture(uint32_t address,uint32_t bytes,unsigned primitive,unsigned stride);
void sho_vertex_watch_write(uint32_t address,uint32_t bytes);
const char *sho_vertex_watch_hle(const char *name);
void sho_vertex_watch_zone(int zone,const char *name,int point);
void sho_vertex_watch_point(const char *tag);
void sho_vertex_watch_finish(void);
void *sho_vertex_watch_memcpy(void *,const void *,size_t,const char *,unsigned);
void *sho_vertex_watch_memmove(void *,const void *,size_t,const char *,unsigned);
void *sho_vertex_watch_memset(void *,int,size_t,const char *,unsigned);
size_t sho_vertex_watch_fread(void *,size_t,size_t,FILE *,const char *,unsigned);
#ifndef SHO_VERTEX_WATCH_IMPLEMENTATION
#define memcpy(d,s,n) sho_vertex_watch_memcpy((d),(s),(n),__FILE__,__LINE__)
#define memmove(d,s,n) sho_vertex_watch_memmove((d),(s),(n),__FILE__,__LINE__)
#define memset(d,v,n) sho_vertex_watch_memset((d),(v),(n),__FILE__,__LINE__)
#define fread(d,s,n,f) sho_vertex_watch_fread((d),(s),(n),(f),__FILE__,__LINE__)
#endif
#endif
