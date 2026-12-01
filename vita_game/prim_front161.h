#ifndef SHO_PRIM_FRONT161_H
#define SHO_PRIM_FRONT161_H
#include "prim_queue161.h"
#include <psprecomp/render.h>
enum {SHO_PRIM161_FINISH=8,SHO_PRIM161_PRESENT=9,SHO_PRIM161_TRANSFER=10,SHO_PRIM161_LIGHT=11};
/* Claude 213: the debug overlay CPU0 drew for this frame (w<0: text). */
#define SHO_OVERLAY213_OPS 24u
typedef struct {int16_t x,y,w,h;char text[116];} sho_overlay213_op;
typedef struct {uint32_t address,stride,format,pc,leaf;uint64_t movies;
 uint32_t overlay_ops;sho_overlay213_op overlay[SHO_OVERLAY213_OPS];} sho_prim161_present;
typedef struct {int restore;} sho_prim161_serial_scope;
int sho_prim161_front_init(const psp_render_backend*,void (*publish)(sho_prim161_batch,uint64_t),void (*wait)(void));
int sho_prim161_front_enabled(void);
int sho_prim161_front_begin(void);
void sho_prim161_front_end(int scope);
const psp_render_backend *sho_prim161_front_backend(void);
int sho_prim161_front_submit(unsigned primitive,unsigned count);
int sho_prim161_front_present(const sho_prim161_present *present);
/* Claude 293: the game's flashlight (flash293.h), in command order. */
int sho_prim161_front_light(const void *light,unsigned bytes);
/* Control completion publishes ordered work without borrowing GPU results.
 * Actual guest framebuffer access still drains through the memory observer. */
int sho_prim161_front_control_finish(void);
void sho_prim161_front_drain(void);
void sho_prim161_front_drain_at(const char *caller,int line);
#define sho_prim161_front_drain() sho_prim161_front_drain_at(__func__,__LINE__)
int sho_prim161_serial_begin(void);
/* Claude 220: why the next serial scope is entered (0x100|GE command, 0x200|rejected
   primitive type, 0x300 block transfer, 0 other) and a per-window report. */
extern unsigned sho_serial220_reason;
/* Claude 254: front-side light planner decision for a GE block transfer (1 = drop). */
int sho_light_skip254(uint32_t src,uint32_t w,uint32_t h,uint32_t bpp);
void sho_prim161_report220(unsigned long long frame);
void sho_prim161_serial_end(int restore);
static inline void sho_prim161_serial_leave(sho_prim161_serial_scope *s){
#ifdef SHO_GE_WALK_FAST
 if(s->restore)
#endif
 sho_prim161_serial_end(s->restore);
}
int sho_ge_capture161(sho_prim161_bank*,sho_prim161_record*,unsigned,unsigned);
void sho_prim161_front_report(uint64_t frame);
/* No borrowed producer records; zero if newer/unpublished work exists. */
uint64_t sho_prim161_front_result_ticket(void);
/* Claude 255: ticket of the last published batch while the front is still
   collecting records after it (0 otherwise). */
uint64_t sho_prim161_front_collecting_ticket(void);
int sho_ge_probe162_index(const sho_prim161_record*,unsigned);
void sho_mem162_set_read8(int (*)(uint32_t,uint8_t*));
int sho_mem161_ready(void);
uint64_t sho_mem161_reserve(unsigned count);
int sho_mem161_vram_mark(uint32_t,unsigned,uint64_t);
#define SHO_PRIM161_STAMPS 1048576u
#endif
