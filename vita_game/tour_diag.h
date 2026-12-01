#ifndef SHO_TOUR_DIAG_H
#define SHO_TOUR_DIAG_H
#include <stdint.h>
typedef struct {uint64_t begin;unsigned epoch;int zone,phase,fragment,ok;uint64_t key;} tour_shader_scope;
void tour_point_begin(int zone,int measure);
void tour_point_report(const char *status);
void tour_render(uint64_t total,uint64_t texture,uint64_t vertex,uint64_t draw,
 unsigned scenes,unsigned records,uint64_t waits,uint64_t wait_us,uint64_t vg,uint64_t fg,
 uint64_t draws,uint64_t triangles);
void tour_memory(const uint32_t values[4]);
void tour_cache_hit(int bundled);
tour_shader_scope tour_shader_begin(uint64_t key,int fragment);
void tour_shader_end(tour_shader_scope *scope);
unsigned tour_shader_count(void);
#endif
