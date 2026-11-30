"""Builder step: the movie table (generated/movie_table.h) from the player's own image.

    python builder/make_movie_table.py --iso <image.iso> --out <movie_table.h> [--compare <old movie_table.h>]

For each /PSP_GAME/USRDIR/MOVIES/*.PMF: the FNV-1a hash of its 2048-byte header (how the movie player recognises the
movie the game opens), the picture count (access unit delimiters in the H.264 stream, as vita_game/movie_avc.c cuts
it) and the sound frame count (ATRAC3plus frames in the 0xBD stream, as vita_game/movie_at3p.c reads them). No file
paths: the Vita decodes both streams from the game's own reads (vrw266, vrw282). No FFmpeg needed.
"""
from pathlib import Path
import argparse, re, sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'research'))
from inspect_origins_assets import iso_files


def fnv(data):
    h = 2166136261
    for b in data: h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def streams(data):
    """The PMF's video (0xE0) and audio (0xBD, without its 4-byte private header) elementary streams."""
    video, audio = bytearray(), bytearray()
    start = int.from_bytes(data[8:12], 'big')
    end = start + int.from_bytes(data[12:16], 'big')
    for at in range(start, min(end, len(data)) - 2047, 2048):
        pk = data[at:at + 2048]
        i = 0
        while i + 6 <= 2048 and pk[i:i + 3] == b'\0\0\1':
            sid = pk[i + 3]
            if sid == 0xBA:
                i += 14 + (pk[i + 13] & 7); continue
            n = int.from_bytes(pk[i + 4:i + 6], 'big'); body = i + 6
            if body + n > 2048: break
            if sid in (0xE0, 0xBD) and n >= 3:
                h = 3 + pk[body + 2]
                if sid == 0xE0 and h <= n: video += pk[body + h:body + n]
                if sid == 0xBD and h + 4 <= n: audio += pk[body + h + 4:body + n]
            i = body + n
    return bytes(video), bytes(audio)


def audio_frames(audio):
    count = pos = 0
    while pos + 8 <= len(audio):
        if audio[pos:pos + 2] != b'\x0f\xd0': raise ValueError('ATRAC3plus sync lost at %d' % pos)
        size = (((audio[pos + 2] & 3) << 8) | audio[pos + 3]) * 8 + 16
        if pos + size > len(audio): break
        pos += size; count += 1
    return count


def table(iso):
    rows = []
    with open(iso, 'rb') as f:
        for e in sorted(iso_files(f), key=lambda e: e['path']):
            p = e['path'].upper()
            if not (p.startswith('/PSP_GAME/USRDIR/MOVIES/') and p.endswith('.PMF')): continue
            f.seek(e['offset']); data = f.read(e['size'])
            if data[:4] != b'PSMF': raise ValueError(p + ': not a PSMF movie')
            video, audio = streams(data)
            pictures = len(re.findall(b'\x00\x00\x01\x09', video))
            rows.append((fnv(data[:2048]), pictures, audio_frames(audio), p.rsplit('/', 1)[1]))
    if not rows: raise ValueError('no movies in the image')
    return rows


def write(rows, out):
    text = ('/* Generated from the player\'s image by builder/make_movie_table.py; no game code, no file paths. */\n'
            '#define SHO_MOVIE_FFMPEG ""\n'
            'static const struct { uint32_t hash, frames, audio_frames; const char *name, *path, *audio; } movie_assets[] = {\n'
            + ''.join('    {0x%08Xu,%du,%du,"%s","",""},\n' % r for r in rows) + '};\n')
    Path(out).write_text(text, encoding='utf-8', newline='\n')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', required=True); ap.add_argument('--out', required=True); ap.add_argument('--compare')
    a = ap.parse_args()
    rows = table(a.iso)
    write(rows, a.out)
    print('movies: %d' % len(rows))
    if a.compare:
        old = {(int(m[1], 16), m[4]): (int(m[2]), int(m[3])) for m in
               re.finditer(r'\{0x([0-9A-F]+)u,(\d+)u,(\d+)u,"([^"]+)"', Path(a.compare).read_text(encoding='utf-8'))}
        bad = 0
        for h, v, s, name in rows:
            if old.get((h, name)) != (v, s): bad += 1; print('DIFF', name, '%08X' % h, (v, s), 'old', old.get((h, name)))
        missing = set(old) - {(h, n) for h, v, s, n in rows}
        print('compare: %d of %d equal; old entries not in this image: %s' % (len(rows) - bad, len(rows),
              sorted('%s %08X' % (n, h) for h, n in missing)))


if __name__ == '__main__':
    main()
