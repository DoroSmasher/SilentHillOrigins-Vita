#ifndef SHO_HLE_PROFILE_H
#define SHO_HLE_PROFILE_H
#include <stdint.h>
enum hle_metric { HLE_CLOCK,HLE_CLOCK_TICK,HLE_CLOCK_READ,HLE_TLS_SELF,HLE_TLS_DEPTH,
 HLE_SCHED,HLE_PICK,HLE_EXPIRE,HLE_GE,HLE_DISPLAY,HLE_DISPLAY_FULL,
 HLE_INTERRUPT,HLE_TIMER,HLE_TIMER_FULL,HLE_NID,HLE_NID_HIT,HLE_NID_SCAN,HLE_METRICS };
typedef struct hle_profile_scope {struct hle_profile_scope *previous;unsigned bucket,stage;} hle_profile_scope;
void hle_profile_enter(hle_profile_scope *,uint32_t);
void hle_profile_leave(hle_profile_scope *);
void hle_profile_note(unsigned);
void hle_profile_stage(unsigned);
void hle_profile_frame(void);
void hle_profile_init(void);
void hle_profile_work(uint32_t,uint64_t);
#endif
