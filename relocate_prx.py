"""Materialize PSP PRX relocations into a separate, fixed-address ELF for AOT.

PRX r_info: low byte = MIPS type, byte 1 = patch segment, byte 2 = target
segment. Algorithm reference: PPSSPP Core/ELF/ElfReader.cpp LoadRelocations.
No emulator execution is involved; original file is never overwritten.
"""
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct


def relocate(source, destination, base=0x08804000):
    source, destination = Path(source), Path(destination)
    if source.resolve() == destination.resolve():
        raise ValueError("Relocated ELF must have a different output path")
    original = source.read_bytes()
    data = bytearray(original)
    u16 = lambda at: struct.unpack_from("<H", original, at)[0]
    u32 = lambda at: struct.unpack_from("<I", original, at)[0]
    if original[:7] != b"\x7fELF\x01\x01\x01" or u16(16) != 0xFFA0 or u16(18) != 8:
        raise ValueError("Expected a decrypted ELF32 LE PSP PRX")
    phoff, shoff = u32(28), u32(32)
    phstride, phnum, shstride, shnum = u16(42), u16(44), u16(46), u16(48)
    if phstride < 32 or shstride < 40 or phoff + phstride * phnum > len(data) or shoff + shstride * shnum > len(data):
        raise ValueError("Malformed ELF tables")
    segments = [struct.unpack_from("<8I", original, phoff + i * phstride) for i in range(phnum)]
    sections = [struct.unpack_from("<10I", original, shoff + i * shstride) for i in range(shnum)]

    def location(segment, offset):
        if segment >= len(segments) or segments[segment][0] != 1:
            raise ValueError("Relocation references an unloaded segment")
        seg = segments[segment]
        if offset + 4 > seg[4] or seg[1] + offset + 4 > len(data):
            raise ValueError("Relocation patch is outside file-backed segment")
        return seg[1] + offset

    counts = Counter()
    for section_index, section in enumerate(sections):
        if section[1] != 0x700000A0:
            continue
        off, size = section[4:6]
        if size % 8 or off + size > len(data):
            raise ValueError("Malformed PRX relocation section")
        records = [struct.unpack_from("<II", original, off + i) for i in range(0, size, 8)]
        for index, (offset, info) in enumerate(records):
            kind, patch, target = info & 255, (info >> 8) & 255, (info >> 16) & 255
            if target >= len(segments) or segments[target][0] != 1:
                raise ValueError("Relocation target segment is not loaded")
            at = location(patch, offset)
            word, addend = u32(at), base + segments[target][2]
            if kind == 2:  # R_MIPS_32: full (possibly unaligned) pointer
                value = (word + addend) & 0xFFFFFFFF
            elif kind == 4:  # R_MIPS_26: j/jal target field
                value = (word & 0xFC000000) | (((word & 0x03FFFFFF) + (addend >> 2)) & 0x03FFFFFF)
            elif kind == 5:  # R_MIPS_HI16; several HI records may share one LO
                low = None
                for low_offset, low_info in records[index + 1:]:
                    if low_info & 255 == 5:
                        continue
                    if low_info & 255 in (1, 6) and low_info >> 8 == info >> 8:
                        low_at = location((low_info >> 8) & 255, low_offset)
                        low = struct.unpack_from("<h", original, low_at)[0]
                        break
                if low is None:
                    raise ValueError(f"No matching LO16 for HI16 at {at:#x}")
                address = ((word & 65535) << 16) + low + addend
                value = (word & 0xFFFF0000) | (((address + 0x8000) >> 16) & 65535)
            elif kind in (1, 6):  # R_MIPS_16 / LO16
                value = (word & 0xFFFF0000) | ((word + addend) & 65535)
            elif kind in (0, 7):  # NONE / GPREL16 (no changes)
                value = word
            else:
                raise ValueError(f"Unsupported relocation type {kind}")
            struct.pack_into("<I", data, at, value)
            # Keep standard REL records as discovery hints, already relocated.
            struct.pack_into("<II", data, off + index * 8, base + segments[patch][2] + offset, kind)
            counts[kind] += 1
        struct.pack_into("<I", data, shoff + section_index * shstride + 4, 9)
    struct.pack_into("<H", data, 16, 2)  # ET_EXEC: addresses are fixed now
    struct.pack_into("<I", data, 24, base + u32(24))
    for index, seg in enumerate(segments):
        if seg[0] == 1:
            struct.pack_into("<II", data, phoff + index * phstride + 8, base + seg[2], base + seg[2])
    for index, sec in enumerate(sections):
        if sec[2] & 2:  # SHF_ALLOC, including NOBITS / BSS
            struct.pack_into("<I", data, shoff + index * shstride + 12, base + sec[3])
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)
    return {"source_sha256": hashlib.sha256(original).hexdigest(),
            "output_sha256": hashlib.sha256(data).hexdigest(), "base": hex(base),
            "entry": hex(base + u32(24)), "relocations": sum(counts.values()),
            "types": dict(counts), "source_unchanged": source.read_bytes() == original,
            "algorithm_reference": "https://github.com/hrydgard/ppsspp/blob/master/Core/ELF/ElfReader.cpp"}


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    options = parser.parse_args()
    report = relocate(options.source, options.destination)
    options.destination.with_suffix(".relocations.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
