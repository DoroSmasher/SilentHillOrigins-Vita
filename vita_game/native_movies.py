"""Build MP4 movies for native Vita playback (sceAvPlayer).

The PMF video is already H.264 Main 480x272; it is copied without re-encoding.
The audio comes from the converted PCM (44.1 kHz s16 stereo) next to the
MJPEG bridge assets and is encoded to AAC-LC 48 kHz. Output: one MP4 per movie
in bringup/vita-game/native-movies/, plus a JSON stamp of the inputs.

Usage: python vita_game/native_movies.py [NAME ...]   (default: KONAMI CLIMAX)
"""
from pathlib import Path
import hashlib, json, re, subprocess, sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'bringup/vita-game/native-movies'
DEFAULT = ['KONAMI', 'CLIMAX']
# Menu backgrounds are pulled by the game (menu_movie_native.c), which keeps
# its own PCM soundtrack; their MP4 is video only, as BGMOVIE.mp4 is.
VIDEO_ONLY = {'BGMOVIE', 'BACK'}


def table():
    text = (ROOT / 'movie_table.h').read_text(encoding='utf-8')
    ffmpeg = Path(re.search(r'SHO_MOVIE_FFMPEG "([^"]+)"', text)[1])
    rows = {}
    for m in re.finditer(r'\{0x[0-9A-Fa-f]+u,(\d+)u,(\d+)u,"([^"]+)","([^"]+)","([^"]*)"\}', text):
        frames, audio_frames, name, video, audio = m.groups()
        rows[name.rsplit('.', 1)[0].upper()] = (Path(video), Path(audio) if audio else None, int(frames))
    return ffmpeg, rows


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest() if path and path.exists() else None


def build(name, ffmpeg, rows):
    video, audio, frames = rows[name]
    # WARN/RECC (bug7b) have no audio stream in their PMF (one stream, 0xE0).
    if name in VIDEO_ONLY or (audio and not audio.exists()):
        audio = None
    OUT.mkdir(parents=True, exist_ok=True)
    target = OUT / f'{name}.mp4'
    stamp = {'video': digest(video), 'audio': digest(audio), 'recipe': 'copy-h264+aac48k-v1'}
    stamp_path = target.with_suffix('.json')
    if target.exists() and stamp_path.exists() and json.loads(stamp_path.read_text()) == stamp:
        return target
    cmd = [str(ffmpeg), '-nostdin', '-hide_banner', '-loglevel', 'error', '-y', '-fflags', '+genpts', '-i', str(video)]
    if audio:
        cmd += ['-f', 's16le', '-ar', '44100', '-ac', '2', '-i', str(audio), '-map', '0:v:0', '-map', '1:a:0',
                '-c:a', 'aac', '-b:a', '160k', '-ar', '48000']
    else:
        cmd += ['-map', '0:v:0']
    cmd += ['-c:v', 'copy', '-avoid_negative_ts', 'make_zero', '-movflags', '+faststart', str(target)]
    subprocess.run(cmd, check=True)
    probe = subprocess.run([str(ffmpeg), '-hide_banner', '-i', str(target)], capture_output=True, text=True).stderr
    stamp_path.write_text(json.dumps(stamp))
    print(name, target.stat().st_size, 'bytes', re.findall(r'(Duration: [^,]+|Video: [^,]+|Audio: [^,]+)', probe))
    return target


if __name__ == '__main__':
    ffmpeg, rows = table()
    for name in sys.argv[1:] or DEFAULT:
        build(name.upper(), ffmpeg, rows)
