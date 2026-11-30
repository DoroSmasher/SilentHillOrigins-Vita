/* F1 E5b: the recorder's collectors without a file (sho_bench_rec.c).
 *
 * The F1 shadow mode (sho_f1_shadow.c) needs every field the recorder reads,
 * from the same hooks, every frame, without the file, the N2 output capture or
 * the writer thread. A table set (the recorder's per-frame tables, one block of
 * sho_rec_shadow_set_bytes()) is handed in; begin arms the hooks for the frame
 * that starts, end (at the next frame hook) closes it like the recorder's frame
 * end (world lights, lamps, the frame row) and returns views of the tables.
 * Texture rows are written per frame (no file to remember them in). While a
 * recording session is open the recorder owns the hooks: begin returns 0. */
#ifndef SHO_REC_SHADOW_H
#define SHO_REC_SHADOW_H
#include <stdint.h>
#include "sho_rec_format.h"

typedef struct {
    shrec_frame frame;
    const shrec_pass *pass; uint32_t npass;
    const shrec_atomic *atomic; uint32_t natomic;
    const shrec_mesh *mesh; uint32_t nmesh;
    const float (*bones)[16]; uint32_t nbones;
    const shrec_light *light; uint32_t nlight;
    const shrec_sector *sector; uint32_t nsector;
    const shrec_texture *texture; uint32_t ntexture;
    const shrec_matfx *matfx; uint32_t nmatfx;
    const shrec_atomic2 *atomic2;
    const shrec_alight *alight; uint32_t nalight;
    const shrec_globals *globals;
    const shrec_sector2 *sector2;
    const shrec_smesh *smesh; uint32_t nsmesh;
    const shrec_matfx2 *matfx2;
    const shrec_spvs *spvs;
    const shrec_list *list; uint32_t nlist;
    uint32_t truncated, truncated2;
    uint64_t collect_us;            /* game-thread time inside the hooks this frame */
    uint32_t hook_calls;
} sho_rec_shadow_view;

uint32_t sho_rec_shadow_set_bytes(void);
/* 1: hooks armed for the frame that starts, collecting into `set`; 0: a recording owns them */
int sho_rec_shadow_begin(void *set);
/* 1: the frame since begin is in *v (pointers into the set given to begin); 0: none */
int sho_rec_shadow_end(sho_rec_shadow_view *v);
#endif
