#ifndef SHO_EARLY_CLIP43_H
#define SHO_EARLY_CLIP43_H
#include <stdint.h>
enum {SHO_E43_KEEP,SHO_E43_SPLIT,SHO_E43_NONFINITE,SHO_E43_EYE,
 SHO_E43_XY,SHO_E43_FAR,SHO_E43_DEPTH,SHO_E43_NEAR,SHO_E43_GUARD,
 SHO_E43_CULL,SHO_E43_REASONS};
typedef struct {
 uint64_t calls,input_vertices,retained_vertices,clip_calculations,clip_hits,
 screen_calculations,screen_hits,matrix_calculations,prepare_ns;
 uint64_t triangles[SHO_E43_REASONS];
} sho_early43_stats;
void sho_ge_early43_configure(int enabled);
void sho_ge_early43_report(sho_early43_stats *out);
unsigned sho_ge_early43_selftest(void);
#endif
