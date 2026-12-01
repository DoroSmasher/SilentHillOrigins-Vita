#ifndef SHO_GAME_NATIVE_CONTROL_H
#define SHO_GAME_NATIVE_CONTROL_H
#include <stdint.h>
#ifdef SHO_RW_RAM_READS_AB
extern unsigned sho_rw_memory_window_enabled;
#endif
extern unsigned sho_game_native_variant,sho_game_ge_matrix_uploads_on;
extern uint64_t sho_game_field_calls,sho_game_lit_calls;
extern uint64_t sho_game_frame_calls,sho_game_pipeline_calls;
void sho_game_native_iteration_begin(void);
#endif
