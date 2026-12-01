/* Optional function breadcrumbs in the existing independent boot watchdog.
 * Only renderer.c is instrumented; no timer, allocation, FILE or scheduler
 * operation is added here. Never overwrite the watchdog's guest PC with ARM PC.
 * A stuck entry remains visible without requiring the entry to return/flush. */
#include <stdint.h>
#include "watch.h"
void game_present(uint32_t,uint32_t,uint32_t);
static unsigned present_entries;
static unsigned capture_active;
#define NO_TRACE __attribute__((no_instrument_function))
uintptr_t NO_TRACE startup_native_trace_reference(void){return (uintptr_t)game_present;}
void NO_TRACE __cyg_profile_func_enter(void *function,void *caller){
 (void)caller;
 if(function==(void*)game_present){
  present_entries++;
  __atomic_store_n(&capture_active,present_entries<=3,__ATOMIC_RELAXED);
 }
 if(__atomic_load_n(&capture_active,__ATOMIC_RELAXED))
  game_watch_note(SHO_W_NATIVE_ENTER,(uint32_t)(uintptr_t)function,0);
}
void NO_TRACE __cyg_profile_func_exit(void *function,void *caller){
 if(__atomic_load_n(&capture_active,__ATOMIC_RELAXED))
  game_watch_note(SHO_W_NATIVE_RETURN,(uint32_t)(uintptr_t)caller,0);
 if(function==(void*)game_present)__atomic_store_n(&capture_active,0,__ATOMIC_RELAXED);
}
