#ifndef SHO_NATIVE_GAME_H
#define SHO_NATIVE_GAME_H
#include <stdint.h>
void game_fatal(const char *what,uint32_t code);
void game_input_tick(void);
void game_debug_init(void);
void game_debug_input(uint32_t buttons);
void game_debug_draw(void);
int game_debug_visible(void);
void game_text(int x,int y,const char *text);
void game_panel(int x,int y,int width,int height);
void game_renderer_init(void);
void game_present(uint32_t addr,uint32_t stride,uint32_t format);
void game_status(const char *message);
void game_audio_init(void);
int game_audio_thread_id(void);
void game_movie_profile(uint64_t read_us,uint64_t decode_us,uint64_t write_us,const uint32_t *rgba,unsigned index);
unsigned char *game_jpeg_reference(const unsigned char *data,unsigned bytes);
void game_io_read_profile(uint32_t fd,uint32_t requested,uint32_t result,unsigned sectors,uint64_t body_ns,uint64_t park_ns);
void game_scheduler_report(void);
void game_scheduler_policy(uint32_t max_ready_us);
void game_dmac_profile(uint64_t elapsed_ns);
void game_ge_prim_profile(uint64_t elapsed_ns);
void game_ge_vertex_profile(uint64_t elapsed_ns,unsigned count);
void game_ge_vertex_sample(int begin);
int game_thread_selftest(void);
#endif
