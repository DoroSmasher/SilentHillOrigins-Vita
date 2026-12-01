/* Host-private GE executor boundary. Generic guest memory fast paths remain
 * untouched; only the separately compiled consumer and its decoder bind here.
 * All callbacks and this view's lifetime belong to the completion ticket. */
#ifndef SHO_PRIM_EXECUTOR161_H
#define SHO_PRIM_EXECUTOR161_H
#include "prim_inputs161.h"
#include <psprecomp/render.h>
typedef struct {
 const sho_prim161_bank *bank;
 const sho_prim161_record *record;
 const psp_render_backend *backend;
 uint64_t serial;
 uint64_t (*serial_now)(void);
 /* A live VRAM pointer is legal ONLY under an exclusive, ordered VRAM lease.
    NULL callbacks forbid VRAM accesses. RAM never delegates to live memory. */
 void *(*vram_ptr)(uint32_t,uint32_t);
 uint64_t (*vram_generation)(uint32_t,uint32_t);
 void (*vram_mark)(uint32_t,uint32_t);
} sho_prim161_view;
void sho_prim161_view_bind(const sho_prim161_view *view);
const psp_render_backend *sho_prim161_backend(void);
void *sho_prim161_ptr(uint32_t address,uint32_t bytes);
const void *sho_prim161_read_ptr(uint32_t address,uint32_t bytes);
uint32_t sho_prim161_mapped_span(uint32_t address);
uint64_t sho_prim161_write_serial(void);
uint64_t sho_prim161_range_generation(uint32_t address,uint32_t bytes);
void sho_prim161_mark_write(uint32_t address,uint32_t bytes);
uint8_t sho_prim161_read8(uint32_t address);
uint16_t sho_prim161_read16(uint32_t address);
uint32_t sho_prim161_read32(uint32_t address);
float sho_prim161_read_f32(uint32_t address);
void sho_prim161_write8(uint32_t address,uint8_t value);
void sho_prim161_write16(uint32_t address,uint16_t value);
void sho_prim161_write32(uint32_t address,uint32_t value);
void sho_prim161_write_f32(uint32_t address,float value);
/* Initializes/executes the PRIVATE copy of GE state. Does not alter front GE
 * registers, advance guest clocks, execute SIGNAL, or mutate live guest RAM. */
size_t sho_prim161_executor_state_size(void);
int sho_prim161_execute(const sho_prim161_view *view);
#endif
