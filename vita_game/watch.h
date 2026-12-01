#ifndef SHO_BOOT_WATCH_H
#define SHO_BOOT_WATCH_H
#include <stdint.h>
enum {
 SHO_W_GUEST=1,SHO_W_HLE_ENTER,SHO_W_HLE_HANDLER,SHO_W_HLE_RETURN,
 SHO_W_HLE_SCHED,SHO_W_HLE_EXIT,SHO_W_MUTEX,SHO_W_MUTEX_DONE,
 SHO_W_COND,SHO_W_COND_DONE,SHO_W_COND_TIMED,SHO_W_COND_TIMED_DONE,
 SHO_W_GE_BEGIN,SHO_W_GE_END,SHO_W_TARGET,SHO_W_TEXTURE,
 SHO_W_SUBMIT,SHO_W_SHADER,SHO_W_DRAW,SHO_W_DRAW_DONE,
 SHO_W_FINISH,SHO_W_FINISH_DONE,SHO_W_PRESENT,SHO_W_PRESENT_DONE,
 SHO_W_NATIVE_ENTER,SHO_W_NATIVE_RETURN
};
void game_watch_start(void);
void game_watch_cpu_report(uint64_t frame);
void game_watch_note(unsigned phase,uint32_t detail,uint32_t pc);
void game_watch_token(int slot,uint32_t uid,unsigned ready,unsigned running,unsigned blocked,unsigned sleeping);
#endif
