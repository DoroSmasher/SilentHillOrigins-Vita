"""The players' build, behind the window (builder/window.ps1, started by BUILD.bat). Also usable from a console.

    python builder/easy_build.py --psp PSP.iso [--ps2 PS2.iso --groups travis,monsters,cutscene] [--hd-movies]
    python builder/easy_build.py              (no options: the images next to BUILD.bat; with a PS2 image all groups)
    python builder/easy_build.py --detect [FILE]   JSON: which .iso files (in the folder, or FILE) are which game
    python builder/easy_build.py --tools-only      download and unpack the tools only

Tools are portable and stay in <repo>/tools, each download checked against its SHA-256: Zig (builds the recompiler),
VitaSDK (the exact snapshot the release packages are built with) and, only for the HD movies, FFmpeg.

The build has three parts, each in its own folder under <repo>/work with a stamp of what it was made from:
  base   the game package (sho_builder.py, the long part) - from the PSP image, our sources, livearea_art.zip
  ps2    the PS2 models (make_ps2_pack.py, a minute) - from both images and the chosen groups
  movies the PS2 story movies in HD (make_ps2_movies.py, long) - from both images
A part is made again only when what it is made from changed: changing only the PS2 choices does not recompile the
game. work/FOR_VITA is then put together from the parts, with WHAT_IS_INSIDE.txt.
"""
from pathlib import Path
import hashlib, json, os, shutil, subprocess, sys, tarfile, time, urllib.request, zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TOOLS = ROOT / 'tools'
WORK = ROOT / 'work'
GROUPS = {'travis': 'PS2 Travis and weapons', 'monsters': 'PS2 monsters', 'cutscene': 'PS2 cutscene characters'}

ZIG = {
    'name': 'Zig 0.17.1', 'size_mb': 96,
    'url': 'https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip',
    'sha256': 'b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e',
    'exe': TOOLS / 'zig-x86_64-windows-0.17.1' / 'zig.exe',
}
SDK = {
    'name': 'VitaSDK (snapshot 2026-09-26)', 'size_mb': 111,
    'url': 'https://github.com/vitasdk/autobuilds/releases/download/sdk-snapshot-20260926.790.1/'
           'vitasdk-x86_64-w64-mingw32-2026-09-26_08-49-25.tar.bz2',
    'sha256': '0d32ac3f8c91f98e964457365e9857ee8f9f244cc7ea3faf53c65607cd1261eb',
    'dir': TOOLS / 'vita-native' / 'vitasdk',   # sho_builder.py's default --sdk
}
FFMPEG = {
    'name': 'FFmpeg 9.1', 'size_mb': 114,
    'url': 'https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip',
    'sha256': 'b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd',
    'bin': TOOLS / 'ffmpeg-9.1-essentials_build' / 'bin',
}


def say(msg=''):
    print(msg, flush=True)


def fail(msg):
    say('\nERROR: ' + msg)
    raise SystemExit(1)


# ---- tools ----
def download(tool, dest):
    """Download to dest (through a .part file) and check its SHA-256."""
    part = dest.with_name(dest.name + '.part')
    say('Downloading %s (%d MB, once)...' % (tool['name'], tool['size_mb']))
    h = hashlib.sha256(); done = 0; shown = -1
    try:
        req = urllib.request.Request(tool['url'], headers={'User-Agent': 'sho-builder'})
        with urllib.request.urlopen(req, timeout=60) as r, open(part, 'wb') as f:
            total = int(r.headers.get('Content-Length') or 0)
            while True:
                block = r.read(1 << 20)
                if not block: break
                f.write(block); h.update(block); done += len(block)
                if total and done * 10 // total != shown:
                    shown = done * 10 // total
                    say('  %3d%%' % (shown * 10))
    except OSError as e:
        part.unlink(missing_ok=True)
        fail('could not download %s: %s\nCheck the internet connection and try again.' % (tool['name'], e))
    if h.hexdigest() != tool['sha256']:
        part.unlink(missing_ok=True)
        fail('the download of %s is damaged (wrong checksum). Try again.' % tool['name'])
    part.replace(dest)


def get_zip_tool(tool, check):
    if check.is_file(): return
    TOOLS.mkdir(exist_ok=True)
    z = TOOLS / (tool['name'].split()[0].lower() + '.zip')
    download(tool, z)
    say('Unpacking %s...' % tool['name'])
    with zipfile.ZipFile(z) as f: f.extractall(TOOLS)
    z.unlink()
    if not check.is_file(): fail('%s unpacked, but %s is missing' % (tool['name'], check))


def get_sdk():
    gcc = SDK['dir'] / 'bin' / 'arm-vita-eabi-gcc.exe'
    if gcc.is_file(): return
    TOOLS.mkdir(exist_ok=True)
    t = TOOLS / 'vitasdk.tar.bz2'
    download(SDK, t)
    say('Unpacking VitaSDK (a minute or two)...')
    if SDK['dir'].exists(): shutil.rmtree(SDK['dir'])   # half-unpacked by an interrupted run
    SDK['dir'].parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(t, 'r:bz2') as f: f.extractall(SDK['dir'].parent, filter='data')   # the archive holds vitasdk/
    t.unlink()
    if not gcc.is_file(): fail('VitaSDK unpacked, but the compiler is missing: %s' % gcc)


# ---- images ----
def image_kind(iso):
    """'psp' (ULUS10285 with the original game program), 'psp-data' (the same code, other texts or tables in it),
    'psp-modified' (changed game code), 'psp-other' (another PSP game or version, or no readable program),
    'ps2' (Europe SLES-55147 or USA SLUS-21731) or 'other'."""
    sys.path.insert(0, str(HERE))
    from sho_builder import read_file, sfo_disc_id, game_program
    try: sfo = read_file(iso, '/PSP_GAME/PARAM.SFO')
    except Exception: sfo = None
    if sfo:
        if sfo_disc_id(sfo) != 'ULUS10285': return 'psp-other'
        program, changed = game_program(iso)
        if not program: return 'psp-other'
        return {None: 'psp', 'data': 'psp-data', 'code': 'psp-modified'}[changed]
    try: cnf = read_file(iso, '/SYSTEM.CNF') or b''
    except Exception: cnf = b''
    return 'ps2' if b'SLES_551.47' in cnf or b'SLUS_217.31' in cnf else 'other'


def detect(files):
    out = {'psp': [], 'ps2': [], 'psp-data': [], 'psp-modified': [], 'other': []}
    for iso in files:
        k = image_kind(iso)
        out[k if k in out else 'other'].append(str(iso))
    return out


# ---- stamps ----
def file_id(p):
    if not p: return None
    st = Path(p).stat()
    return [str(Path(p).resolve()), st.st_size, int(st.st_mtime)]


def tree_hash(paths):
    """Hash of our files (all of the repository but tools/, work/, images and archives)."""
    h = hashlib.sha256()
    for top in paths:
        top = Path(top)
        files = [top] if top.is_file() else sorted(p for p in top.rglob('*') if p.is_file())
        for p in files:
            rel = p.relative_to(ROOT).as_posix()
            if rel.split('/')[0] in ('tools', 'work', '.git') or '__pycache__' in rel: continue
            if p.suffix.lower() in ('.iso', '.zip', '.cso'): continue
            h.update(rel.encode() + b'\0' + p.read_bytes() + b'\0')
    return h.hexdigest()


def part_ready(folder, stamp, result):
    s = folder / 'stamp.json'
    try: return result.is_file() and json.loads(s.read_text(encoding='utf-8')) == stamp
    except Exception: return False


def part_done(folder, stamp):
    (folder / 'stamp.json').write_text(json.dumps(stamp, indent=1), encoding='utf-8')


def run(cmd, what):
    say()
    r = subprocess.run([str(c) for c in cmd], cwd=str(ROOT))
    if r.returncode: fail('%s failed (see the lines above)' % what)


def link_or_copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    try: os.link(src, dst)
    except OSError: shutil.copyfile(src, dst)


# ---- the build ----
def build(psp, ps2, groups, hd, internal, modified):
    t0 = time.time()
    WORK.mkdir(exist_ok=True)
    art = ROOT / 'livearea_art.zip'
    src = tree_hash([ROOT])

    say('This build will contain:')
    say('  - the game, from %s' % psp.name)
    say('  - LiveArea pictures: %s' % ('livearea_art.zip' if art.is_file() else 'placeholders (no livearea_art.zip)'))
    for g in GROUPS: say('  - %s: %s' % (GROUPS[g], 'yes' if g in groups else 'no (PSP model)'))
    say('  - PS2 movies in HD: %s' % ('yes' if hd else 'no (PSP movies)'))
    say()

    # 1. the game package
    base = WORK / 'base'
    stamp = {'psp': file_id(psp), 'art': file_id(art) if art.is_file() else None, 'internal': internal, 'src': src}
    vpk = base / 'FOR_VITA' / 'SilentHillOrigins.vpk'
    if part_ready(base, stamp, vpk):
        say('The game: already built from the same image and sources, not compiled again.')
    else:
        get_zip_tool(ZIG, ZIG['exe']); get_sdk()
        if base.exists(): shutil.rmtree(base)
        run([sys.executable, HERE / 'sho_builder.py', '--iso', psp, '--work', base, '--zig', ZIG['exe'],
             '--sdk', SDK['dir'], *(['--internal'] if internal else []),
             *(['--allow-modified'] if modified else [])], 'the game build')
        part_done(base, stamp)

    # 2. the PS2 models
    pack = None
    if ps2 and groups:
        part = WORK / 'ps2'
        stamp = {'psp': file_id(psp), 'ps2': file_id(ps2), 'groups': sorted(groups),
                 'src': tree_hash([HERE / 'make_ps2_pack.py', HERE / 'ps2_pack', HERE / 'ps2_travis'])}
        pack = part / 'ps2pack.bin'
        if part_ready(part, stamp, pack):
            say('PS2 models: already made with the same choice.')
        else:
            if part.exists(): shutil.rmtree(part)
            part.mkdir()
            say('PS2 models: %s (about a minute)' % ', '.join(GROUPS[g] for g in GROUPS if g in groups))
            run([sys.executable, HERE / 'make_ps2_pack.py', '--psp-iso', psp, '--ps2-iso', ps2, '--work', part / 'tmp',
                 '--out', pack, '--groups', ','.join(g for g in GROUPS if g in groups)], 'the PS2 models')
            shutil.rmtree(part / 'tmp', ignore_errors=True)
            part_done(part, stamp)

    # 3. the HD movies
    movies = None
    if ps2 and hd:
        part = WORK / 'movies'
        stamp = {'psp': file_id(psp), 'ps2': file_id(ps2), 'src': tree_hash([HERE / 'make_ps2_movies.py'])}
        movies = part / 'ux0' / 'data' / 'sho_native' / 'movies_hd'
        if part_ready(part, stamp, part / 'MANIFEST.txt'):
            say('PS2 movies in HD: already made.')
        else:
            get_zip_tool(FFMPEG, FFMPEG['bin'] / 'ffmpeg.exe')
            if part.exists(): shutil.rmtree(part)
            say('PS2 movies in HD: converting every story movie (slow: tens of minutes)')
            run([sys.executable, HERE / 'make_ps2_movies.py', '--ps2-iso', ps2, '--psp-iso', psp, '--out', part,
                 '--ffmpeg', FFMPEG['bin'], '--threads', str(max(2, (os.cpu_count() or 4) - 1))], 'the HD movies')
            part_done(part, stamp)

    # 4. FOR_VITA from the parts
    ready = WORK / 'FOR_VITA'
    if ready.exists(): shutil.rmtree(ready)
    data = ready / 'ux0' / 'data' / 'sho_native'
    link_or_copy(vpk, ready / 'SilentHillOrigins.vpk')
    link_or_copy(psp, data / 'game.iso')
    if pack: link_or_copy(pack, data / 'ps2' / 'ps2pack.bin')
    if movies:
        for f in sorted(movies.iterdir()): link_or_copy(f, data / 'movies_hd' / f.name)
    shutil.copyfile(base / 'FOR_VITA' / 'HOW_TO_INSTALL.txt', ready / 'HOW_TO_INSTALL.txt')
    inside = ['This package holds:',
              '  - SilentHillOrigins.vpk: the game (install with VitaShell)',
              '  - ux0/data/sho_native/game.iso: your PSP image (%s)' % psp.name]
    if pack: inside.append('  - ux0/data/sho_native/ps2/ps2pack.bin: %s' % ', '.join(GROUPS[g] for g in GROUPS if g in groups))
    if movies: inside.append('  - ux0/data/sho_native/movies_hd: the PS2 story movies in HD')
    inside += ['', 'Copy the folder ux0/data/sho_native to ux0:data/ on the Vita (it adds and replaces files).']
    if not pack: inside.append('No PS2 models in this build: if the Vita has ux0:data/sho_native/ps2 from an earlier '
                               'build, delete that folder to get the PSP models back.')
    if not movies: inside.append('No HD movies in this build: if the Vita has ux0:data/sho_native/movies_hd from an '
                                 'earlier build, delete that folder to get the PSP movies back.')
    (ready / 'WHAT_IS_INSIDE.txt').write_text('\n'.join(inside) + '\n', encoding='utf-8')
    say('\n' + '\n'.join(inside))
    say('\nDONE in %d min. The files for the Vita: %s' % ((time.time() - t0) / 60, ready))


def main():
    a = sys.argv[1:]
    def opt(name):
        if name not in a: return None
        i = a.index(name)
        if i + 1 >= len(a): fail('%s needs a value' % name)
        return a[i + 1]
    if '--detect' in a:
        f = opt('--detect') if a.index('--detect') + 1 < len(a) else None
        files = [Path(f)] if f else sorted(set(ROOT.glob('*.iso')) | set(ROOT.glob('*.ISO')))
        print(json.dumps(detect(files)), flush=True)
        return
    if '--tools-only' in a:
        get_zip_tool(ZIG, ZIG['exe']); get_sdk()
        say('Tools ready: %s, %s' % (ZIG['name'], SDK['name']))
        return
    psp, ps2, groups = opt('--psp'), opt('--ps2'), opt('--groups')
    hd, internal = '--hd-movies' in a, '--internal' in a
    if not psp:   # console use: the images next to BUILD.bat
        found = detect(sorted(set(ROOT.glob('*.iso')) | set(ROOT.glob('*.ISO'))))
        usable = found['psp'] + found['psp-data'] + found['psp-modified']
        if not usable: fail('no image of Silent Hill Origins (PSP, USA, ULUS10285) in %s' % ROOT)
        psp = usable[0]
        if not ps2 and found['ps2']: ps2 = found['ps2'][0]
        if groups is None and ps2: groups = ','.join(GROUPS)
    psp = Path(psp)
    kind = image_kind(psp) if psp.is_file() else None
    if kind == 'psp-modified' and '--allow-modified' not in a:
        fail('%s has changed game code (a translation or a patch). It may not build or may not work.\n'
             'To try anyway, add --allow-modified.' % psp)
    if kind not in ('psp', 'psp-data', 'psp-modified'): fail('%s is not Silent Hill Origins for PSP, USA (ULUS10285), as .iso' % psp)
    if ps2:
        ps2 = Path(ps2)
        if not ps2.is_file() or image_kind(ps2) != 'ps2':
            fail('%s is not Silent Hill Origins for PS2, Europe (SLES-55147) or USA (SLUS-21731), as .iso' % ps2)
    groups = [g for g in (groups or '').split(',') if g]
    bad = [g for g in groups if g not in GROUPS]
    if bad: fail('unknown PS2 group: %s (travis, monsters, cutscene)' % ', '.join(bad))
    if (groups or hd) and not ps2: fail('the PS2 choices need the PS2 image (Europe SLES-55147 or USA SLUS-21731)')
    build(psp, ps2, groups, hd, internal, kind == 'psp-modified')


if __name__ == '__main__':
    main()
