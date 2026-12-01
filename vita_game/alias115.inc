/* Claude: bounded alias dependency trace (diagnostic only).
 *
 * Purpose (COORDINATION "proceed with bounded alias dependency trace"): show,
 * in order, every potential write, texture read, import, resolve, export,
 * copy, CPU access and display read touching the targets during exactly two
 * stable frames, so that a later review can decide whether the rows carried
 * between aliased targets (0404C000 rows 272.. == 040D4000 rows 0..) are ever
 * read before being overwritten. The trace only records: it never exports,
 * imports, finishes, or changes proofs/epochs. Events go to a fixed buffer;
 * overflow is counted and reported (an incomplete trace proves nothing).
 * The buffer is printed in bounded chunks on later presents; those frames
 * must be excluded from timing.
 *
 * Event fields: type, line (source line of the caller), frame index within
 * the capture (0/1), target address, row/column span, and four type-specific
 * words (see sho_at_dump).
 *
 * UV (after each DRAW): texel-space bounds of the packet's vertex texture
 * coordinates, y=v range, x=u range (floor/ceil), a=flags (1 projective
 * tex_q!=1, 2 non-finite, 4 not screen space, 8 clamped to +-30000), b=texture w|h<<16, c=texture
 * address. Vertex bounds are the hull of the sampled positions for affine
 * mapping; projective or non-finite packets stay unbounded. */
enum { AT_WRITE = 1, AT_SAMPLE, AT_IMPORT, AT_IMPORTED, AT_RESOLVE, AT_EXPORT, AT_COPY, AT_PRESENT,
       AT_CPU, AT_CPU_TEX, AT_DRAW, AT_UV, AT_STATE, AT_ISSUE, AT_VCOL };
#ifndef SHO_ALIAS115_TRACE
#define SHO_ALIAS115_TRACE 1   /* Claude 130: on, armed only by a snapshot request (L+R+START) */
#endif
#if SHO_ALIAS115_TRACE
typedef struct { uint8_t type, frame; uint16_t line; uint32_t target; int16_t y0, y1, x0, x1; uint32_t a, b, c, d; } sho_at_event;
#define SHO_AT_MAX 32768
static sho_at_event sho_at_buf[SHO_AT_MAX];
static unsigned sho_at_n, sho_at_dropped, sho_at_state, sho_at_frame, sho_at_printed;
/* state: 0 waiting, 1 capturing, 2 printing, 3 done */
static int sho_at_prim = -1;   /* primitive of the live draw being emitted; -1 = not a live draw */

static void sho_at(uint8_t type, int line, uint32_t target, int y0, int y1, int x0, int x1,
                   uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    if (sho_at_state != 1) return;
    if (sho_at_n >= SHO_AT_MAX) { sho_at_dropped++; return; }
    sho_at_event *e = &sho_at_buf[sho_at_n++];
    e->type = type; e->frame = (uint8_t)sho_at_frame; e->line = (uint16_t)line; e->target = target;
    e->y0 = (int16_t)y0; e->y1 = (int16_t)y1; e->x0 = (int16_t)x0; e->x1 = (int16_t)x1;
    e->a = a; e->b = b; e->c = c; e->d = d;
}
/* Draw state flags for a potential write: what can leave old bytes alive. */
static uint32_t sho_at_state_flags(void) {
    return (uint32_t)(blend_state.enable & 1) | (uint32_t)(blend_state.alpha_test & 1) << 1 |
           (uint32_t)(ztest & 1) << 2 | (uint32_t)(zwrite & 1) << 3 | (uint32_t)(blend_state.stencil_test & 1) << 4 |
           (uint32_t)(blend_state.colour_test & 1) << 5 | (uint32_t)(blend_state.logic_enable & 1) << 6 |
           (uint32_t)(blend_state.pixel_mask != 0) << 7 | (uint32_t)(suppress_texture & 1) << 8 |
           (uint32_t)(light_plan.mode & 3) << 9 | (uint32_t)(mixed.active & 1) << 11;
}
static void sho_at_targets(void) {
    for (unsigned i = 0; i < nt; i++)
        fprintf(stderr, "AT TARGET addr=%08X stride=%u fmt=%d gw=%u gh=%u w=%u h=%u shadow=%d\n", targets[i].addr,
                (unsigned)live_info[i].stride, live_info[i].fmt, targets[i].gw, targets[i].gh, targets[i].w, targets[i].h,
                targets[i].addr == SG_SHADOW);
}
/* Called at every present, before its own events. Capture starts at the
 * first present at or after `start` once the resident path is stable and no
 * movie runs, and stops two presents later. */
/* Claude 130: armed by sho_at_arm() (snapshot request), not at frame 600; a
 * finished trace can be armed again. */
static int sho_at_armed;
static void sho_at_arm(void) { if (sho_at_state == 0 || sho_at_state == 3) { sho_at_armed = 1; sho_at_state = 0; } }
static void sho_at_present(uint64_t frame, int stable) {
    (void)stable;
    if (sho_at_state == 0 && sho_at_armed) {
        sho_at_armed = 0;
        sho_at_state = 1; sho_at_frame = 0; sho_at_n = sho_at_dropped = 0;
        fprintf(stderr, "AT CAPTURE BEGIN frame=%llu\n", (unsigned long long)frame);
        sho_at_targets();
        return;
    }
    if (sho_at_state == 1) {
        if (++sho_at_frame < 2) return;
        sho_at_state = 2; sho_at_printed = 0;
        fprintf(stderr, "AT CAPTURE END frame=%llu events=%u dropped=%u complete=%d\n", (unsigned long long)frame,
                sho_at_n, sho_at_dropped, sho_at_dropped == 0);
        return;
    }
    if (sho_at_state == 2) {
        static const char *names[] = {"?", "WRITE", "SAMPLE", "IMPORT", "IMPORTED", "RESOLVE", "EXPORT", "COPY",
                                      "PRESENT", "CPU", "CPU_TEX", "DRAW", "UV", "STATE", "ISSUE", "VCOL"};
        unsigned end = sho_at_printed + 2000 < sho_at_n ? sho_at_printed + 2000 : sho_at_n;
        for (unsigned k = sho_at_printed; k < end; k++) {
            const sho_at_event *e = &sho_at_buf[k];
            fprintf(stderr, "AT %u f=%u %s L%u t=%08X y=%d..%d x=%d..%d a=%08X b=%08X c=%08X d=%08X\n", k, e->frame,
                    e->type < 16 ? names[e->type] : "?", e->line, e->target, e->y0, e->y1, e->x0, e->x1, e->a, e->b, e->c, e->d);
        }
        sho_at_printed = end;
        if (end >= sho_at_n) { sho_at_state = 3; fprintf(stderr, "AT DUMP DONE events=%u\n", sho_at_n); }
    }
}
#else
/* Archived trace is opt-in; no buffer, argument evaluation or dump in release. */
static int sho_at_prim = -1;
#define sho_at(...) ((void)0)
#define sho_at_state_flags() 0u
#define sho_at_present(...) ((void)0)
#define sho_at_arm() ((void)0)
#endif
