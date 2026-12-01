/* PC-only P233 inventory. No scheduler or renderer policy changes. */
#ifndef SHO_HOST_WAIT_INVENTORY_H
#define SHO_HOST_WAIT_INVENTORY_H
#include <stdint.h>
typedef struct host_wait_scope {
 struct host_wait_scope *parent;
 const char *name;
 uint64_t start,cpu,wait_ns;
 uint32_t nid,pc,uid;
 unsigned stage,active;
} host_wait_scope;
host_wait_scope host_wait_begin(const char *name);
host_wait_scope host_hle_begin(uint32_t nid);
host_wait_scope host_function_begin(const char *name);
void host_wait_end(host_wait_scope *scope);
void host_hle_end(host_wait_scope *scope);
void host_hle_bind(host_wait_scope *scope);
void host_wait_stage(unsigned stage);
int host_wait_owns_token(void);
#define HOST_WAIT_SCOPE(name) host_wait_scope host_wait_scope_auto __attribute__((cleanup(host_wait_end)))=host_wait_begin(name)
#define HOST_HLE_SCOPE(nid) host_wait_scope host_hle_scope_auto __attribute__((cleanup(host_hle_end)))=host_hle_begin(nid)
#define HOST_FUNCTION_SCOPE(name) host_wait_scope host_function_scope_auto __attribute__((cleanup(host_hle_end)))=host_function_begin(name);host_hle_bind(&host_function_scope_auto)
#endif
