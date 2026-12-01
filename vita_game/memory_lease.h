#ifndef SHO_MEMORY_LEASE_H
#define SHO_MEMORY_LEASE_H
#include <stdint.h>
typedef struct { unsigned char *ram,*module; uint32_t module_base,module_size;
 uint64_t *ram_versions,*module_versions,*serial; } sho_ram_lease;
/* Borrowed only across a leaf function under the serialized guest token. */
int sho_memory_lease_open(sho_ram_lease *lease);
#endif
