"""One-click build, started by BUILD.bat: fetches the tools into <repo>/tools (once), finds the game image in the
repository folder and runs sho_builder.py.

    BUILD.bat                    (or: tools\\python\\python.exe builder\\easy_build.py)
    BUILD.bat --tools-only       only download and unpack the tools

The tools are portable and stay inside the repository folder (nothing is installed, nothing goes to the user's
profile): Zig (builds the recompiler) and VitaSDK (the Vita compiler), each checked against its SHA-256 before use.
The VitaSDK snapshot is the exact one the release packages are built with, so a player's eboot.bin matches ours.

Images, put next to BUILD.bat:
  - the PSP game, USA, ULUS10285, as .iso (required);
  - the PS2 game, Europe, SLES-55147, as .iso (optional: models from the PS2 version).
Any other options are passed on to sho_builder.py (for example --internal).
"""
from pathlib import Path
import hashlib, os, shutil, subprocess, sys, tarfile, time, urllib.request, zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TOOLS = ROOT / 'tools'
WORK = ROOT / 'work'

ZIG = {
    'name': 'Zig 0.17.1',
    'url': 'https://ziglang.org/download/0.17.1/zig-x86_64-windows-0.17.1.zip',
    'sha256': 'b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e',
    'size_mb': 96,
    'exe': TOOLS / 'zig-x86_64-windows-0.17.1' / 'zig.exe',
}
SDK = {
    'name': 'VitaSDK (snapshot 2026-09-26)',
    'url': 'https://github.com/vitasdk/autobuilds/releases/download/sdk-snapshot-20260926.790.1/'
           'vitasdk-x86_64-w64-mingw32-2026-09-26_08-49-25.tar.bz2',
    'sha256': '0d32ac3f8c91f98e964457365e9857ee8f9f244cc7ea3faf53c65607cd1261eb',
    'size_mb': 111,
    'dir': TOOLS / 'vita-native' / 'vitasdk',   # sho_builder.py's default --sdk
}


def fail(msg):
    print('\nERROR: ' + msg, flush=True)
    raise SystemExit(1)


def download(tool, dest):
    """Download to dest (via a .part file) and check its SHA-256."""
    part = dest.with_name(dest.name + '.part')
    print('Downloading %s (%d MB, once)...' % (tool['name'], tool['size_mb']), flush=True)
    h = hashlib.sha256(); done = 0; shown = -1
    try:
        req = urllib.request.Request(tool['url'], headers={'User-Agent': 'sho-builder'})
        with urllib.request.urlopen(req, timeout=60) as r, open(part, 'wb') as f:
            total = int(r.headers.get('Content-Length') or 0)
            while True:
                block = r.read(1 << 20)
                if not block: break
                f.write(block); h.update(block); done += len(block)
                if total:
                    pct = done * 100 // total
                    if pct // 10 != shown:
                        shown = pct // 10
                        print('  %3d%%' % pct, flush=True)
    except OSError as e:
        part.unlink(missing_ok=True)
        fail('could not download %s: %s\nCheck the internet connection and run BUILD.bat again.' % (tool['name'], e))
    if h.hexdigest() != tool['sha256']:
        part.unlink(missing_ok=True)
        fail('the download of %s is damaged (wrong checksum). Run BUILD.bat again.' % tool['name'])
    part.replace(dest)


def get_zig():
    if ZIG['exe'].is_file(): return ZIG['exe']
    TOOLS.mkdir(exist_ok=True)
    z = TOOLS / 'zig.zip'
    download(ZIG, z)
    print('Unpacking Zig...', flush=True)
    with zipfile.ZipFile(z) as f: f.extractall(TOOLS)
    z.unlink()
    if not ZIG['exe'].is_file(): fail('Zig unpacked, but zig.exe is not where it should be: %s' % ZIG['exe'])
    return ZIG['exe']


def get_sdk():
    gcc = SDK['dir'] / 'bin' / 'arm-vita-eabi-gcc.exe'
    if gcc.is_file(): return SDK['dir']
    TOOLS.mkdir(exist_ok=True)
    t = TOOLS / 'vitasdk.tar.bz2'
    download(SDK, t)
    print('Unpacking VitaSDK (a minute or two)...', flush=True)
    dest = SDK['dir'].parent
    if SDK['dir'].exists(): shutil.rmtree(SDK['dir'])   # a half-unpacked one from an interrupted run
    dest.mkdir(parents=True, exist_ok=True)
    with tarfile.open(t, 'r:bz2') as f: f.extractall(dest, filter='data')   # the archive holds the folder vitasdk/
    t.unlink()
    if not gcc.is_file(): fail('VitaSDK unpacked, but the compiler is not where it should be: %s' % gcc)
    return SDK['dir']


def find_images():
    """The PSP image (ULUS10285) and, if present, the PS2 image (SLES-55147) among the .iso files next to BUILD.bat."""
    sys.path.insert(0, str(HERE))
    from sho_builder import read_file, sfo_disc_id
    psp, ps2, other = [], [], []
    for iso in sorted(ROOT.glob('*.iso')) + sorted(ROOT.glob('*.ISO')):
        if iso in psp or iso in ps2 or iso in other: continue
        try: sfo = read_file(iso, '/PSP_GAME/PARAM.SFO')
        except Exception: sfo = None
        if sfo:
            (psp if sfo_disc_id(sfo) == 'ULUS10285' else other).append(iso); continue
        try: cnf = read_file(iso, '/SYSTEM.CNF') or b''
        except Exception: cnf = b''
        (ps2 if b'SLES_551.47' in cnf else other).append(iso)
    return psp, ps2, other


def main():
    args = sys.argv[1:]
    tools_only = '--tools-only' in args
    args = [a for a in args if a != '--tools-only']
    print('Silent Hill Origins for PS Vita: build\n', flush=True)
    zig, sdk = get_zig(), get_sdk()
    print('Tools ready: %s, %s\n' % (ZIG['name'], SDK['name']), flush=True)
    if tools_only: return
    psp, ps2, other = find_images()
    if not psp:
        msg = 'no image of Silent Hill Origins (PSP, USA, ULUS10285) in this folder:\n  %s\n' % ROOT
        if other: msg += 'Found, but not the right game or version: %s\n' % ', '.join(p.name for p in other)
        fail(msg + 'Put your .iso of the game here (not .cso) and run BUILD.bat again.')
    if len(psp) > 1: fail('more than one ULUS10285 image here (%s): keep one.' % ', '.join(p.name for p in psp))
    print('Game image: %s' % psp[0].name, flush=True)
    if ps2: print('PS2 image (models from the PS2 version): %s' % ps2[0].name, flush=True)
    if WORK.exists():   # a fresh work folder every time: nothing left over from an earlier build
        print('Removing the previous build (work folder)...', flush=True)
        shutil.rmtree(WORK)
    cmd = [sys.executable, str(HERE / 'sho_builder.py'), '--iso', str(psp[0]), '--work', str(WORK),
           '--zig', str(zig), '--sdk', str(sdk)]
    if ps2 and '--ps2-iso' not in args: cmd += ['--ps2-iso', str(ps2[0])]
    print(flush=True)
    r = subprocess.run(cmd + args, cwd=str(ROOT))
    if r.returncode: raise SystemExit(r.returncode)
    print('\nReady: %s\nWhat to copy to the Vita: %s' % (WORK / 'FOR_VITA', WORK / 'FOR_VITA' / 'HOW_TO_INSTALL.txt'),
          flush=True)


if __name__ == '__main__':
    main()
