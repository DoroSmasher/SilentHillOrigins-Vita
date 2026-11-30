"""RW DMorph (0x122) geometry data, as the game reads it (089478D4): u32 count; per target: u32 name length, name,
u32 flags (2 positions, 0x10 normals, 8 colours, 4 uv), u32 ?, u32 rle bytes, u32 vertex count, rle, the deltas
by flags, the bounding sphere (16 bytes)."""
import struct
def targets(b, at):
    o = at; n = struct.unpack_from('<I', b, o)[0]; o += 4; out = []
    for k in range(n):
        ln = struct.unpack_from('<I', b, o)[0]; o += 4
        name = b[o:o + ln].split(b'\0')[0].decode(); o += ln
        fl, x, rl, nv = struct.unpack_from('<4I', b, o); o += 16
        rle = b[o:o + rl]; o += rl
        pos = nrm = None
        if nv:
            if fl & 2: pos = [struct.unpack_from('<3f', b, o + 12 * i) for i in range(nv)]; o += 12 * nv
            if fl & 0x10: nrm = [struct.unpack_from('<3f', b, o + 12 * i) for i in range(nv)]; o += 12 * nv
            if fl & 8: o += 4 * nv
            if fl & 4: o += 8 * nv
        sph = struct.unpack_from('<4f', b, o); o += 16
        out.append({'name': name, 'flags': fl, 'x': x, 'rle': rle, 'nv': nv, 'pos': pos, 'nrm': nrm, 'sphere': sph})
    return out, o
