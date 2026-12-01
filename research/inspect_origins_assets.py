"""Read-only ISO/ARC/RW audit. Writes research results, never game files."""
from pathlib import Path
import collections, hashlib, json, struct, subprocess, zlib

ROOT = Path(__file__).resolve().parent
OURS = ROOT.parent / 'inputs/our_image.txt'   # our PC only (never packed)
ISO = Path(OURS.read_text(encoding='utf-8').splitlines()[0].strip()) if OURS.is_file() else None
OUT = ROOT / 'origins-asset-audit'

def u32(data, pos=0):
    return struct.unpack_from('<I', data, pos)[0]

def iso_files(f):
    f.seek(16 * 2048)
    pvd = f.read(2048)
    assert pvd[:7] == b'\x01CD001\x01'
    root = pvd[156:190]
    seen = set()
    def walk(lba, size, prefix):
        assert (lba, size) not in seen
        seen.add((lba, size))
        f.seek(lba * 2048)
        data = f.read(size)
        pos = 0
        while pos < size:
            n = data[pos]
            if not n:
                pos = (pos // 2048 + 1) * 2048
                continue
            rec = data[pos:pos+n]
            assert n >= 34 and len(rec) == n
            name = rec[33:33+rec[32]]
            pos += n
            if name in (b'\x00', b'\x01'):
                continue
            name = name.decode('ascii').split(';')[0]
            lba2, size2 = u32(rec, 2), u32(rec, 10)
            path = prefix + '/' + name
            if rec[25] & 2:
                yield from walk(lba2, size2, path)
            else:
                yield dict(path=path, offset=lba2*2048, size=size2)
    return list(walk(u32(root, 2), u32(root, 10), ''))

def arc_entries(data):
    magic, count, hdr, names_pos, names_size = struct.unpack_from('<4s4I', data)
    assert magic == b'A2.0' and count < 100000
    assert 20+16*count <= len(data) and names_pos+names_size <= len(data)
    names = data[names_pos:names_pos+names_size]
    entries = []
    for i in range(count):
        n, off, stored, raw = struct.unpack_from('<4I', data, 20+16*i)
        assert n < len(names) and off+stored <= len(data)
        end = names.index(0, n)
        name = names[n:end].decode('ascii')
        entries.append(dict(name=name, offset=off, stored=stored, raw=raw))
    return entries

def payload(arc, entry):
    data = arc[entry['offset']:entry['offset']+entry['stored']]
    if entry['raw']:
        dec = zlib.decompressobj()
        data = dec.decompress(data) + dec.flush()
        assert dec.eof and not dec.unused_data and len(data) == entry['raw']
    return data

def chunks(data, start=0, end=None):
    end = len(data) if end is None else end
    pos = start
    while pos < end:
        assert pos+12 <= end, ('chunk header', pos, end)
        ident, size, version = struct.unpack_from('<3I', data, pos)
        assert pos+12+size <= end, ('chunk bounds', ident, pos, size, end)
        yield dict(id=ident, offset=pos, size=size, version=version)
        pos += 12+size
    assert pos == end

def resource(data):
    """0x716 metadata and aligned item lengths from DataStreamParser.cpp."""
    segments = []
    for c in chunks(data):
        if c['id'] != 0x716:
            continue
        pos = c['offset']+12
        limit = pos+c['size']
        meta_size = u32(data, pos)
        meta_start = pos+4
        pos = meta_start
        def string():
            nonlocal pos
            n = u32(data, pos)
            pos += 4
            assert n <= 4096 and pos+n <= limit
            val = data[pos:pos+n].split(b'\0')[0].decode('utf8', errors='replace')
            pos += n
            return val
        unknown = string()
        extra = struct.unpack_from('<Q2I', data, pos)
        pos += 16
        kind, target, source = string(), string(), string()
        last = u32(data, pos)
        pos += 4
        assert pos == meta_start+meta_size, ('meta size', pos, meta_start, meta_size)
        items = []
        while pos < limit:
            size = u32(data, pos)
            pos += 4
            assert pos+size <= limit
            item = data[pos:pos+size]
            items.append(dict(offset=pos, size=size, prefix=item[:32].hex(),
                              sha256=hashlib.sha256(item).hexdigest()))
            # Some retail sections omit alignment after the final item.
            pos += size if pos+size == limit else (size+3)&~3
        assert pos == limit
        segments.append(dict(type=kind, target=target, source=source, unknown=unknown,
                             extra=extra, last=last, items=items))
    return segments

def main():
    OUT.mkdir(exist_ok=True)
    summary = dict(iso=dict(path=str(ISO), size=ISO.stat().st_size), archives=[], errors=[])
    inventory = []
    resources = []
    with ISO.open('rb') as f:
        files = iso_files(f)
        summary['iso']['files'] = files
        for file in files:
            if not file['path'].upper().endswith('.ARC'):
                continue
            f.seek(file['offset'])
            arc = f.read(file['size'])
            entries = arc_entries(arc)
            exts, magic, types = collections.Counter(), collections.Counter(), collections.Counter()
            for e in entries:
                data = payload(arc, e)
                exts[Path(e['name']).suffix.lower()] += 1
                magic[data[:4].hex()] += 1
                rec = dict(archive=file['path'], **e, bytes=len(data), prefix=data[:32].hex(),
                           sha256=hashlib.sha256(data).hexdigest(), ps2_bsp_pattern=data.count(bytes.fromhex('050401000100')))
                inventory.append(rec)
                if data[:4] in (b'\x16\x07\x00\x00', b'\x1c\x07\x00\x00'):
                    try:
                        segs = resource(data)
                        types.update(s['type'] for s in segs)
                        resources.append(dict(archive=file['path'], name=e['name'], segments=segs))
                        # Selected raw samples for subsequent standalone inspection.
                        if any(t in e['name'].lower() for t in ('travis', 'truck', 'dh_1_exterior', 'ho_b_hallway2', 'th_1_eastcorridor')):
                            (OUT / ('sample-' + Path(e['name']).name)).write_bytes(data)
                    except Exception as err:
                        summary['errors'].append(dict(name=e['name'], error=str(err)))
            summary['archives'].append(dict(path=file['path'], entries=len(entries),
                sha256=hashlib.sha256(arc).hexdigest(), extensions=dict(exts), prefixes=dict(magic),
                resource_types=dict(types), resource_count=sum(r['archive']==file['path'] for r in resources)))
    repos = {}
    for name in ('sparagas-silent-hill','leeao-origins-ps2','consolgames-tools'):
        repos[name] = subprocess.check_output(['git','-C',str(ROOT/name),'rev-parse','HEAD'],text=True).strip()
    summary['repos'] = repos
    (OUT/'inventory.json').write_text(json.dumps(inventory,indent=2),encoding='utf8')
    (OUT/'resources.json').write_text(json.dumps(resources,indent=2),encoding='utf8')
    (OUT/'summary.json').write_text(json.dumps(summary,indent=2),encoding='utf8')
    print(json.dumps(dict(archives=[{k:a[k] for k in ('path','entries','resource_count','resource_types')} for a in summary['archives']],
                         errors=summary['errors'], repos=repos),indent=2))

if __name__ == '__main__':
    main()
