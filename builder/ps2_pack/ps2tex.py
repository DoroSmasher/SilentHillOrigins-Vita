"""PS2 native textures of a package (RW 3.7 'PS2\\0' rasters), kept palettized for the Vita (GXM P8 / P4).
After tmp/ps2chars/tools/texdec.py (librw ps2raster.cpp: swizzle(), unswizzleRaster, the transfer's minimum size;
the CSM1 palette order) and builder/make_ps2_travis.py, in plain Python (no numpy).
A texture: {'name', 'w', 'h', 'depth' 4 / 8 / 32, 'palette' (RwRGBA bytes, 16 or 256 entries; None for 32),
'texels' (depth 8: w*h index bytes; depth 4: w*h indices one a byte, packed later; depth 32: w*h*4 RGBA)}.
PS2 alpha: 0x80 = opaque -> x2, clamped to 255."""
import struct
import rwps2, rwmisc

PSM = {0: 'PSMCT32', 1: 'PSMCT24', 2: 'PSMCT16', 0xA: 'PSMCT16S', 0x13: 'PSMT8', 0x14: 'PSMT4'}
_PERM = {}


def _perm(W, H, logw):
    k = (W, H)
    if k in _PERM: return _PERM[k]
    mask = (1 << (logw + 2)) - 1; out = [0] * (W * H)
    for y in range(H):
        yi = y & 3; yb = y - yi
        Y1 = (y >> 1) & 1; Y2 = (y >> 2) & 1
        ny = (yi & 1) | ((yi >> 1) & ~1)
        for x in range(W):
            xx = x ^ ((Y1 ^ Y2) << 2)
            nx = (xx & 7) | ((xx >> 1) & ~7)
            n = ((yi >> 1) & 1) | ((xx >> 3) & 1) << 1
            out[y * W + x] = (yb << logw) + ((n | nx << 2 | ny << (logw - 1 + 2)) & mask)
    _PERM[k] = out
    return out


def _alpha(a): return 255 if a >= 0x80 else a * 2


def decode(d, at, size):
    """the texture chunk at `at` -> a texture dict, or None when it is not a PS2 raster this decodes"""
    p = at + 12; end = p + size
    ch = list(rwps2.chunks(d, p, end))
    if not ch or d[ch[0][1]:ch[0][1] + 4] != b'PS2\x00': return None
    names = [d[c[1]:c[1] + c[2]].split(b'\0')[0].decode('latin1') for c in ch if c[0] == 2]
    st = [c for c in ch if c[0] == 1]
    if len(st) < 2: return None
    sub = list(rwps2.chunks(d, st[1][1], st[1][1] + st[1][2]))
    h = sub[0][1]; data = d[sub[1][1]:sub[1][1] + sub[1][2]]
    w, hh, dep, rf = struct.unpack_from('<iiiI', d, h); ver = rf >> 16
    tex0 = struct.unpack_from('<Q', d, h + 16)[0]; psm = (tex0 >> 20) & 0x3F; cpsm = (tex0 >> 51) & 0xF
    pix, pal = struct.unpack_from('<II', d, h + 48)
    hdr = 0x50 if ver >= 2 else 0
    t = {'name': names[0] if names else '', 'w': w, 'h': hh, 'psm': PSM.get(psm, hex(psm))}
    if dep == 32:
        # GUESS (no swizzle for 32-bit texels: a GS host->local transfer of PSMCT32 is in rectangle order)
        px = data[hdr:hdr + w * hh * 4]
        if len(px) != w * hh * 4: return None
        out = bytearray(px)
        for k in range(3, len(out), 4): out[k] = _alpha(out[k])
        t.update(depth=32, palette=None, texels=bytes(out))
        return t
    if dep not in (4, 8): return None
    minw, minh = (16, 4) if dep == 8 else (32, 4)
    W, H = max(w, minw), max(hh, minh)
    logw = (W - 1).bit_length()
    raw = data[hdr:hdr + W * H * dep // 8]
    if dep == 8: src = raw
    else:
        src = bytearray(len(raw) * 2); src[0::2] = bytes(x & 15 for x in raw); src[1::2] = bytes(x >> 4 for x in raw)
    perm = _perm(W, H, logw)
    idx = bytearray(w * hh)
    for y in range(hh):
        row = perm[y * W:y * W + w]
        idx[y * w:(y + 1) * w] = bytes(src[q] for q in row)
    pd = data[pix + hdr:pix + pal]
    n = 1 << dep
    if cpsm == 0:
        P = [tuple(pd[4 * k:4 * k + 4]) for k in range(n)]
    else:
        P = []
        for k in range(n):
            v = struct.unpack_from('<H', pd, 2 * k)[0]
            P.append(((v & 31) * 255 // 31, ((v >> 5) & 31) * 255 // 31, ((v >> 10) & 31) * 255 // 31, 0x80 if v >> 15 else 0))
    if n == 256: P = [P[(k & 0xE7) | ((k & 0x10) >> 1) | ((k & 0x08) << 1)] for k in range(256)]
    pal_bytes = bytearray()
    for r, g, b, a in P: pal_bytes += bytes((r, g, b, _alpha(a)))
    t.update(depth=dep, palette=bytes(pal_bytes), texels=bytes(idx))
    return t


def package_textures(d):
    """{lowercase name: texture} of every PS2 raster in the package (the first of a name wins)"""
    out = {}
    for at, s in rwmisc.find_chunks(d, 0x15):
        try: t = decode(d, at, s)
        except Exception: t = None
        if t and t['name'].lower() not in out: out[t['name'].lower()] = t
    return out


def finish(t, alpha_is_mask=False):
    """for the pack: palette entries no texel uses made opaque (the driver blends a mesh whose texture has any
    alpha below 255, vrw_texture.c transparent_of); cut-out when a texel is not opaque. -> (texture, cutout)
    cam5: alpha_is_mask (the texture of a PS2 material with a MatFX environment map): its alpha is the reflection's
    mask, not coverage (60-98% of such texels are below 128 on opaque nurses, guns, costumes): made 255, no cut-out"""
    if t['depth'] == 32:
        if alpha_is_mask:
            px = bytearray(t['texels'])
            for k in range(3, len(px), 4): px[k] = 255
            t = dict(t); t['texels'] = bytes(px); return t, False
        cut = any(t['texels'][k] < 255 for k in range(3, len(t['texels']), 4))
        return t, cut
    used = set(t['texels'])
    pal = bytearray(t['palette'])
    for k in range(len(pal) // 4):
        if k not in used or alpha_is_mask: pal[4 * k + 3] = 255
        if k not in used: pal[4 * k:4 * k + 3] = bytes(3)
    cut = any(pal[4 * k + 3] < 255 for k in used)
    t = dict(t); t['palette'] = bytes(pal)
    return t, cut


def packed_texels(t):
    """the texels as the pack stores them: rows packed; depth 4: two a byte, the first in the low nibble (the PSP's
    PAL4 order, which the driver hands to GXM P4 unchanged)"""
    if t['depth'] != 4: return t['texels']
    w, h = t['w'], t['h']; rb = (w + 1) // 2; out = bytearray(rb * h); src = t['texels']
    for y in range(h):
        for x in range(0, w, 2):
            lo = src[y * w + x]; hi = src[y * w + x + 1] if x + 1 < w else 0
            out[y * rb + x // 2] = lo | hi << 4
    return bytes(out)
