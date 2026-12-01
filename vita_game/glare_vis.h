/* g2 (2026-11-03): light-glare visibility, the pure part (no GXM, host-testable).
 *
 * The game's glare lights (REA 08848118) draw a small occlusion quad at the
 * light with stencil ALWAYS/0xFF, ops ZERO/ZERO/REPLACE: the stencil becomes
 * 0xFF where the light passes the depth test, 0 where it is hidden. The PSP
 * then sampled that stencil (the framebuffer alpha) at the light's centre
 * into an off-screen pixel and read the pixel back next frame (088EBF08);
 * 088EC0E0 zeroed the pixel when the light was off or off screen.
 *
 * On the Vita the stencil is a GPU-only plane, so the question "is the
 * stencil non-zero at the light's centre" is asked the Vita way: a GXM
 * visibility test. ngx_glare.inc draws a quad over the light's pixel inside
 * the open main scene, colour writes off, stencil NOT_EQUAL 0, with the
 * front/back visibility test counting into index = slot. Each GPU core writes
 * its own counters; a slot is visible when any core counted a sample.
 *
 * The result is one bit per slot (sho_glare_visible). A clear (088EC0E0) bumps
 * the slot's epoch, so a probe recorded before the clear cannot set the bit
 * again when its GPU result arrives afterwards. */
#ifndef SHO_GLARE_VIS_H
#define SHO_GLARE_VIS_H
#include <stdint.h>
#define SHO_GLARE_SLOTS 32u
#define SHO_GLARE_CORES 4u                       /* SGX543MP4 */
#define SHO_GLARE_STRIDE (SHO_GLARE_SLOTS * 4u)  /* bytes per core in the visibility buffer */
#define SHO_GLARE_BANK_BYTES (SHO_GLARE_STRIDE * SHO_GLARE_CORES)

/* The slots of `probed` whose counters (any core) are non-zero. */
static inline uint32_t sho_glare_fold(const volatile uint32_t *vis, uint32_t probed){
    uint32_t visible = 0;
    for (unsigned s = 0; s < SHO_GLARE_SLOTS; s++) {
        if (!(probed >> s & 1u)) continue;
        uint32_t any = 0;
        for (unsigned c = 0; c < SHO_GLARE_CORES; c++) any |= vis[c * SHO_GLARE_SLOTS + s];
        if (any) visible |= 1u << s;
    }
    return visible;
}
/* The slots of a bank whose epoch at the probe still is the slot's epoch. */
static inline uint32_t sho_glare_current(uint32_t probed, const uint32_t *probe_epoch, const uint32_t *now_epoch){
    uint32_t valid = 0;
    for (unsigned s = 0; s < SHO_GLARE_SLOTS; s++)
        if ((probed >> s & 1u) && probe_epoch[s] == now_epoch[s]) valid |= 1u << s;
    return valid;
}
/* The new result bits: slots measured (`valid`) take their answer, others keep theirs. */
static inline uint32_t sho_glare_merge(uint32_t old, uint32_t valid, uint32_t visible){
    return (old & ~valid) | (visible & valid);
}
/* The probe's pixel as the original's vertex holds it: trunc.w.s, then the
 * low 16 bits (sh) as a signed through-mode coordinate. */
static inline int sho_glare_coord(float f){
    const int32_t t = (f >= -2147483648.0f && f < 2147483648.0f) ? (int32_t)f : (int32_t)0x7FFFFFFF;
    return (int16_t)(uint16_t)(uint32_t)t;
}
/* The original returns the red byte of the probe pixel: the stencil there (0xFF / 0). */
static inline uint32_t sho_glare_byte(uint32_t visible, unsigned slot){
    return slot < SHO_GLARE_SLOTS && (visible >> slot & 1u) ? 0xFFu : 0u;
}
#endif
