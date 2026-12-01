/* Bounded RAM trace: append never performs file I/O or allocates. */
#ifndef SHO_GXM_TRACE_BUFFER_H
#define SHO_GXM_TRACE_BUFFER_H
#include <stdio.h>
#include <stdarg.h>
typedef struct {char *data;size_t capacity,length;unsigned dropped;} sho_trace_buffer;
static void sho_trace_printf(sho_trace_buffer *b,const char *fmt,...){
 if(b->length>=b->capacity){b->dropped++;return;}
 va_list ap;va_start(ap,fmt);int n=vsnprintf(b->data+b->length,b->capacity-b->length,fmt,ap);va_end(ap);
 if(n<0||(size_t)n>=b->capacity-b->length){b->dropped++;return;}
 b->length+=(size_t)n;
}
#endif
