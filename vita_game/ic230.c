/* Claude 230 (diagnostic, SHO_IC230=1 builds only): per-function executed
 * MIPS instructions and entries, reported about once a second as
 * PERF IC230 wall_ms=... ADDR=entries/instructions ... (exact, cumulative
 * since the previous line). */
#include <psp2/kernel/processmgr.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ic230.h"

uint64_t sho230_c[SHO230_SLOTS], sho230_e[SHO230_SLOTS];
static const uint32_t names230[SHO230_SLOTS] = {
    0x08863AF0, 0x08951530, 0x0886432C, 0x08955BF0, 0x08991D30, 0x0886490C, 0x088DE724, 0x08982E6C,
    0x0896AC54, 0x089671D0, 0x08995EEC, 0x0893E864, 0x0898A92C, 0x089962C8, 0x0896C8E4, 0x0899617C,
    0x088F5B14, 0x088F5D1C, 0x0898A7E4, 0x0894A5E4, 0x0896586C, 0x089487AC, 0x088FBE78, 0x088E5FCC,
    0x0896A2C0, 0x08980444, 0x0896CBE4, 0x08964C24, 0x0895AB4C, 0x089827B0, 0x0893CBB4, 0x0894AE10,
    0x0897FA28, 0x08943324, 0x089CE784, 0x08967398, 0x0896AB84, 0x08969EE8, 0x088F5998, 0x08993874,
};
void sho230_report(void) {
    static uint64_t last;
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (!last) { last = now; memset(sho230_c, 0, sizeof sho230_c); memset(sho230_e, 0, sizeof sho230_e); return; }
    if (now - last < 1000000u) return;
    fprintf(stderr, "PERF IC230 wall_ms=%.3f", (now - last) / 1e3);
    for (unsigned i = 0; i < SHO230_SLOTS; i++)
        if (sho230_e[i] || sho230_c[i])
            fprintf(stderr, " %08X=%llu/%llu", (unsigned)names230[i], (unsigned long long)sho230_e[i], (unsigned long long)sho230_c[i]);
    fprintf(stderr, " fields=entries/exclusive_mips_instructions exact=1\n");
    memset(sho230_c, 0, sizeof sho230_c); memset(sho230_e, 0, sizeof sho230_e);
    last = now;
}
