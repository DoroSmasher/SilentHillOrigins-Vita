/* P225 desktop-only exclusive timing. No instrumentation in device code. */
#ifndef SHO_MATRIX_PROFILE_H
#define SHO_MATRIX_PROFILE_H
#include <stdint.h>
enum matrix_cost { MATRIX_CHECK, MATRIX_READ, MATRIX_WRITE, MATRIX_MEMO,
 MATRIX_MATH, MATRIX_DOT, MATRIX_PROBE, MATRIX_POOL, MATRIX_COSTS };
uint64_t matrix_profile_begin(unsigned category);
void matrix_profile_end(unsigned category,uint64_t start);
void matrix_profile_enter(unsigned function);
void matrix_profile_leave(unsigned function);
void matrix_profile_report(void);
void matrix_profile_init(void);
#define MATRIX_TIMED(category,expression) ({uint64_t mt_=matrix_profile_begin(category); __typeof__(expression) mv_=(expression); matrix_profile_end(category,mt_);mv_;})
#define MATRIX_TIMED_VOID(category,expression) do{uint64_t mt_=matrix_profile_begin(category);expression;matrix_profile_end(category,mt_);}while(0)
#endif
