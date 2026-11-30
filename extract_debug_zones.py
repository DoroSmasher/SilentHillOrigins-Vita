"""Generate the local debug catalog from the user's A2.0 SH.ARC."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import xml.etree.ElementTree as ET
import zlib

ROOT = Path(__file__).resolve().parent

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--out', type=Path, help='builder (2026-11-25): write the tables and their reports here, not into the source tree')
    args = parser.parse_args()
    inc = args.out or ROOT/'gpu'; rep = args.out or ROOT/'bringup'
    inc.mkdir(parents=True, exist_ok=True); rep.mkdir(parents=True, exist_ok=True)
    with args.archive.open('rb') as f:
        magic, count, _, table, size = struct.unpack('<4s4I', f.read(20))
        if magic != b'A2.0' or count > 100000:
            raise ValueError('Expected an A2.0 archive')
        f.seek(table)
        names = f.read(size)
        f.seek(20)
        entries = [struct.unpack('<4I', f.read(16)) for _ in range(count)]
        assets = {names[n:].split(b'\0')[0].decode('ascii').lower():
                  names[n:].split(b'\0')[0].decode('ascii') for n, _, _, _ in entries}
        for n, offset, packed, unpacked in entries:
            if names[n:].split(b'\0')[0].lower() == b'bootmenu.xml':
                f.seek(offset)
                xml = f.read(packed)
                if unpacked:
                    xml = zlib.decompress(xml)
                if unpacked and len(xml) != unpacked:
                    raise ValueError('Truncated bootmenu')
                break
        else:
            raise ValueError('bootmenu.xml missing')
    zones, flags = [], []
    for level in ET.fromstring(xml).findall('LEVEL'):
        for zone in level.findall('ZONE'):
            name = assets[zone.attrib['zonename'].lower()]
            data = [(x.attrib['trigname'], x.attrib['value'] == 'true') for x in zone.findall('DATA')]
            zones.append(dict(group=level.attrib['id'], label=zone.attrib['id'],
                              zone=name, filter=zone.attrib.get('filter', ''),
                              first=len(flags), count=len(data)))
            flags.extend(data)
    quote = lambda x: json.dumps(x, ensure_ascii=True)
    output = ['/* Locally extracted from the user-owned bootmenu.xml. Do not distribute assets. */',
              'static const debug_flag debug_flags[] = {']
    output += [f' {{{quote(name)}, {int(value)}}},' for name, value in flags]
    output += ['};', 'static const debug_zone debug_zones[] = {']
    output += [' {' + ', '.join([quote(z[k]) for k in ('group', 'label', 'zone', 'filter')]
                               + [str(z['first']), str(z['count'])]) + '},' for z in zones]
    output += ['};', '#define DEBUG_ZONE_COUNT (sizeof debug_zones / sizeof *debug_zones)']
    (inc/'debug_zones.inc').write_text('\n'.join(output)+'\n', encoding='utf-8')
    (rep/'debug-zones.json').write_text(json.dumps(dict(
        xml_sha256=hashlib.sha256(xml).hexdigest(), zones=zones, flags=flags), indent=2)+'\n')
    from debug_story_catalog import boolean_condition_keys
    story_keys, scanned = boolean_condition_keys(args.archive, [z['zone'] for z in zones])
    story = ['/* Local retail boolean-condition metadata; debug reset presets only. */',
             'static const char *const debug_story_keys[] = {']
    story += [f' {quote(name)},' for name in story_keys]
    story += ['};', '#define DEBUG_STORY_KEY_COUNT (sizeof debug_story_keys / sizeof *debug_story_keys)']
    (inc/'debug_story_defaults.inc').write_text('\n'.join(story)+'\n', encoding='utf-8')
    (rep/'debug-story-defaults.json').write_text(json.dumps(dict(
        bootmenu_sha256=hashlib.sha256(xml).hexdigest(), zones_scanned=scanned,
        boolean_keys=story_keys, policy='only declared DataTrigger boolean keys referenced by relays; seed absent keys false after debug preset reset; preserve existing and undeclared values'), indent=2)+'\n')
    print(f'Extracted {len(zones)} presets, {len(flags)} flags')
    print(f'Extracted {len(story_keys)} boolean condition keys from {scanned} retail zones')

if __name__ == '__main__':
    main()
