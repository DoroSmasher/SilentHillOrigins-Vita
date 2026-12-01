#ifndef SHO_PROFILER_H
#define SHO_PROFILER_H
#include <stdint.h>
/* Published state for the 00.23 sampler (vita_game/profiler.c). */
extern volatile uint32_t sho_prof_fn, sho_prof_hle, sho_prof_ge;
enum { SHO_PROF_GE_LIST = 1, SHO_PROF_GXM_FINISH = 2, SHO_PROF_PRESENT = 3,
       SHO_PROF_PRESENT_IMPORT = 4, SHO_PROF_PRESENT_COPY = 5, SHO_PROF_PRESENT_OUTPUT = 6,
       SHO_PROF_END_SCENE = 7, SHO_PROF_PERF_REPORT = 8 };
void sho_profiler_start(void);
#include <stdio.h>
void sho_profiler_counts(FILE *out, uint64_t frame);
#endif
