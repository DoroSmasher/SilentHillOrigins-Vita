
#include "memory_lease.h"
int sho_memory_lease_open(sho_ram_lease *lease) {
 /* A raw fast access may never bypass a callback or diagnostic observer. */
 if(!psp_mem.ram || g_access_profile || g_access_barrier_enabled ||
    g_write_observer || (g_wwatch && g_warmed)) return 0;
 *lease=(sho_ram_lease){psp_mem.ram,g_module,g_module_base,g_module_size,
                      g_ram_write,g_module_write,&g_write_serial};
 return 1;
}
