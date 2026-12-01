/* Claude 82/84 (diagnostic): see fn82.c. */
#ifndef SHO_FN82_H
#define SHO_FN82_H
#include <stdint.h>
#ifndef SHO_FN82_FULL
#define SHO_FN82_FULL 0
#endif
#define SHO82_SLOTS 87
typedef struct { uint32_t address; uint64_t calls, sampled, us, hle_us; } sho82_slot;
extern sho82_slot sho82[SHO82_SLOTS];
typedef struct {uint64_t wall,guest,all_guest;int slot;uint32_t uid;int valid;} sho82_guest_clock;
typedef struct {uint64_t at,hle;sho82_guest_clock clock;unsigned slot;int thread,sampled,native_outer;} sho82_scope;
sho82_scope sho82_enter(unsigned slot,uint32_t address);
void sho82_leave(sho82_scope *scope);
sho82_guest_clock wall44_fn82_clock(void);
void sho82_tick(uint64_t now);
void sho82_game_frame(void);
void sho82_frame_step(float substeps,float raw_dt,float scaled_dt,float simulation_dt);
typedef struct {uint64_t begin,target,guest_before,id,iteration;uint32_t pc,uid;int slot,valid;} sho82_vblank_scope;
sho82_vblank_scope sho82_vblank_enter(uint32_t pc,uint64_t target,uint64_t guest_before);
void sho82_vblank_leave(const sho82_vblank_scope *scope,uint64_t guest_after);
uint64_t sho84_thread_hle(int *slot);
uint64_t sho84_thread_hle_at(int slot);
uint64_t sho83_hle_enter(void);
void sho83_hle_leave(uint64_t *time);
uint64_t sceKernelGetProcessTimeWide(void);
/* Claude 86: callback targets of selected jalr sites, timed like SHO82_CALL. */
typedef struct { uint32_t target; uint64_t calls, sampled, us; } sho86_slot;
sho86_slot *sho86_find(uint32_t target);
void psp_dispatch(uint32_t target);
#define SHO86_JALR(t) do { \
    const uint32_t t86_ = (t); sho86_slot *q86_ = sho86_find(t86_); \
    if (__builtin_expect(q86_ && (!(q86_->calls++ & 7) || SHO_FN82_FULL), 0)) { \
        const uint64_t a86_ = sceKernelGetProcessTimeWide(); psp_dispatch(t86_); \
        q86_->us += sceKernelGetProcessTimeWide() - a86_; q86_->sampled++; \
    } else psp_dispatch(t86_); \
} while (0)
#define SHO82_SCOPE(slot,addr) sho82_scope sho82_auto __attribute__((cleanup(sho82_leave)))=sho82_enter(slot,addr)
#define SHO82_CALL(slot,addr,body) do {SHO82_SCOPE(slot,addr);body;} while(0)
#endif
