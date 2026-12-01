"""Boolean story-key metadata recovered from the user's retail zone streams.

This does not infer story progress. A reset debug preset starts absent boolean
conditions at false; its explicit DATA values take precedence. Ordinary game
loads and transitions never use this catalogue.
"""
import re
import struct
import zlib

def entries(path):
    with path.open('rb') as f:
        magic, count, _, offset, size = struct.unpack('<4s4I', f.read(20))
        if magic != b'A2.0': raise ValueError('Expected retail A2.0 archive')
        f.seek(offset); names = f.read(size)
        f.seek(20); table = list(struct.iter_unpack('<4I', f.read(count * 16)))
    return {names[n:].split(b'\0')[0].decode('ascii'): (o, p, u) for n, o, p, u in table}

def read_entry(path, table, name):
    offset, packed, unpacked = table[name]
    with path.open('rb') as f:
        f.seek(offset); data = f.read(packed)
    if unpacked:
        data = zlib.decompress(data)
        if len(data) != unpacked: raise ValueError('Truncated zone ' + name)
    return data

def behaviours(data):
    for match in re.finditer(b'\x04\x07\x00\x00', data):
        start = match.start()
        if start + 16 > len(data): continue
        _, size, version = struct.unpack_from('<III', data, start)
        end = start + 12 + size
        if version != 0x1c020065 or end > len(data): continue
        if struct.unpack_from('<I', data, start + 12)[0] != 0: continue
        pos = start + 16; classes = {}; current = None
        while pos + 8 <= end:
            length, kind = struct.unpack_from('<II', data, pos)
            if not length: break
            if length < 8 or pos + length > end: break
            value = data[pos + 8:pos + length]
            if kind == 0x80000000:
                current = value.split(b'\0')[0].decode('ascii')
                classes[current] = {}
            elif current is not None and kind < 0x20000000:
                classes[current][kind] = value
            pos += length
        if current is not None: yield start, classes

def boolean_condition_keys(path, zone_names):
    table = entries(path); keys = set(); declared = set(); zones = 0
    for name in sorted(set(zone_names)):
        data = read_entry(path, table, name); zones += 1
        for _, classes in behaviours(data):
            setter = classes.get('DataTrigger', {})
            declaration = setter.get(0, b'').split(b'\0')[0]
            if declaration: declared.add(declaration.decode('ascii'))
            relay = classes.get('CMessageRelay', {})
            key = relay.get(11, b'').split(b'\0')[0]
            if key:
                text = key.decode('ascii')
                if not all(32 <= ord(ch) < 127 for ch in text):
                    raise ValueError('Invalid boolean condition name')
                keys.add(text)
    # Only keys explicitly written by the game's boolean DataTrigger class.
    # Relay strings also contain inventory keys and the literal placeholder
    # <None>; creating those as false would change unrelated predicates.
    return sorted(keys & declared), zones
