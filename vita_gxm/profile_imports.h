/* Optional kernel imports must be resolved before either entry point is called. */
#ifndef SHO_PROFILE_IMPORTS_H
#define SHO_PROFILE_IMPORTS_H
#include "psp2_gpuprof_diagnostic.h"
/* Admit only the standard ARM kernel syscall trampoline. An unresolved
 * import can have a nonzero local stub address, so NULL checks are insufficient. */
static inline int sho_profile_syscall_stub(const uint32_t words[4]){
 return (words[0]&0xfff0f000u)==0xe300c000u&&words[1]==0xef000000u&&words[2]==0xe12fff1eu;
}
typedef struct sho_profile_api {
 int (*get_info)(Psp2GpuProfInfo *);
 int (*read_diagnostic)(const Psp2GpuProfDiagnosticConfig *,Psp2GpuProfDiagnostic *);
} sho_profile_api;
static inline int sho_profile_query(sho_profile_api api,Psp2GpuProfInfo *info){
 if(!api.get_info||!api.read_diagnostic)return PSP2_GPUPROF_OFFLINE;
 return api.get_info(info);
}
#endif
