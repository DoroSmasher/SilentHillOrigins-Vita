/* 00.71: may a GE block transfer drop a target's GPU-only pixels instead of
 * reading them back first?
 *
 * Only when every GPU-dirty pixel of the target is overwritten by the
 * transfer's destination rectangle: then the readback would be thrown away
 * by the copy that follows. Byte geometry: the target is `pitch` bytes per row
 * from `base`, its dirty rectangle is rows [y0,y1) and bytes [bx0,bx1) of each
 * row. The destination is h rows of `bytes` bytes from `dst`, `dpitch` bytes
 * apart. Different pitches, a destination row that wraps past the end of a
 * target row, or any uncovered dirty byte answer 0. */
#ifndef SHO_XFER_DISCARD71_H
#define SHO_XFER_DISCARD71_H
#include <stdint.h>
static int sho_xfer_covers71(uint32_t base, uint32_t pitch, int y0, int y1, uint32_t bx0, uint32_t bx1,
                             uint32_t dst, uint32_t dpitch, uint32_t bytes, uint32_t h) {
    if (!pitch || pitch != dpitch || !bytes || !h || y0 >= y1 || bx0 >= bx1) return 0;
    const int64_t off = (int64_t)dst - (int64_t)base;
    const int64_t row0 = off >= 0 ? off / pitch : -((-off + pitch - 1) / pitch);
    const int64_t col0 = off - row0 * (int64_t)pitch;            /* 0 <= col0 < pitch */
    if (col0 + bytes > pitch) return 0;                           /* a row wraps */
    return row0 <= y0 && (int64_t)y1 <= row0 + (int64_t)h &&
           col0 <= (int64_t)bx0 && (int64_t)bx1 <= col0 + (int64_t)bytes;
}
#endif
