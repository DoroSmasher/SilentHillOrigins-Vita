/* PC-only observation contract, absent from Vita builds. */
#ifndef SHO_FLASHLIGHT_TRACE_H
#define SHO_FLASHLIGHT_TRACE_H
#include <stdint.h>
void flashlight_trace_write(uint32_t address,uint32_t bytes);
void flashlight_trace_access(uint32_t address,uint32_t bytes,int kind);
void flashlight_trace_observer(int active);
void flashlight_trace_enter(void);
void flashlight_trace_leave(unsigned *scope);
#endif
