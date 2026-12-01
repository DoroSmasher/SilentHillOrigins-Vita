/* Vita's linked newlib has no FILE locking. Serialize BEFORE touching FILE,
 * not only inside log126's later write callback. Link with --wrap below so
 * already-built game/runtime objects and compiler-folded fputs are covered.
 * Re-entry from libc (fprintf -> fwrite, fflush(NULL), etc.) is per-thread.
 * Never hand off the cooperative guest token while owning this mutex. */
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include "guest_preemption.h"

static pthread_mutex_t stdio_mutex=PTHREAD_MUTEX_INITIALIZER;
static _Thread_local unsigned stdio_depth;
typedef struct {unsigned previous_guest_depth;} safe_stdio_scope;
static safe_stdio_scope stdio_enter(void){
 safe_stdio_scope s={0};
#if defined(SHO_GUEST_PREEMPT) || defined(SHO_GUEST_PREEMPT_PROFILE)
 s.previous_guest_depth=guest_preempt_hold();
#endif
 int saved=errno;
 if(!stdio_depth&&pthread_mutex_lock(&stdio_mutex))_Exit(121);
 stdio_depth++;errno=saved;return s;
}
static void stdio_leave(safe_stdio_scope *s){
 int saved=errno;
 if(!--stdio_depth&&pthread_mutex_unlock(&stdio_mutex))_Exit(122);
#if defined(SHO_GUEST_PREEMPT) || defined(SHO_GUEST_PREEMPT_PROFILE)
 guest_preempt_release(&s->previous_guest_depth);
#else
 (void)s;
#endif
 errno=saved;
}
#define STDIO_SCOPE safe_stdio_scope scope __attribute__((cleanup(stdio_leave)))=stdio_enter()
int __real_vfprintf(FILE *,const char *,va_list);
int __real_fputs(const char *,FILE *);
int __real_fputc(int,FILE *);
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
int __real_fflush(FILE *);
int __wrap_vfprintf(FILE *f,const char *format,va_list args){
 STDIO_SCOPE;return __real_vfprintf(f,format,args);
}
int __wrap_fprintf(FILE *f,const char *format,...){
 STDIO_SCOPE;va_list args;va_start(args,format);
 int rc=__real_vfprintf(f,format,args);va_end(args);return rc;
}
int __wrap_printf(const char *format,...){
 STDIO_SCOPE;va_list args;va_start(args,format);
 int rc=__real_vfprintf(stdout,format,args);va_end(args);return rc;
}
int __wrap_vprintf(const char *format,va_list args){
 STDIO_SCOPE;return __real_vfprintf(stdout,format,args);
}
int __wrap_fputs(const char *s,FILE *f){STDIO_SCOPE;return __real_fputs(s,f);}
int __wrap_fputc(int c,FILE *f){STDIO_SCOPE;return __real_fputc(c,f);}
int __wrap_putc(int c,FILE *f){STDIO_SCOPE;return __real_fputc(c,f);}
int __wrap_putchar(int c){STDIO_SCOPE;return __real_fputc(c,stdout);}
int __wrap_puts(const char *s){
 STDIO_SCOPE;if(__real_fputs(s,stdout)==EOF)return EOF;
 return __real_fputc('\n',stdout)==EOF?EOF:0;
}
size_t __wrap_fwrite(const void *p,size_t size,size_t count,FILE *f){
 STDIO_SCOPE;return __real_fwrite(p,size,count,f);
}
int __wrap_fflush(FILE *f){STDIO_SCOPE;return __real_fflush(f);}
