"""Builder step 1 (2026-11-24): the game's code as C from the player's own image.

    python builder/make_game_code.py --iso <image.iso> --out <dir> --cc <zig.exe> [--compare <dir>]

image -> /PSP_GAME/SYSDIR/BOOT.BIN -> relocated ELF (relocate_prx.py, base 08804000) -> function seeds
(common_seeds.c) -> recompiled C (analysis_compare.c emit, our allegrexrecomp) -> the probe calls and the split
into batch-NNN.c of 256 functions (as bringup_check.py did for bringup/generated). Nothing of the game is stored
in this repository: everything comes from the image given here. --compare: sha256 of every output file against
an existing folder (bringup/generated).
"""
from pathlib import Path
import argparse, hashlib, json, re, subprocess, sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'research'))
from relocate_prx import relocate
from inspect_origins_assets import iso_files

RECOMP = ROOT / 'repo/tools/allegrexrecomp'
CORE = ['decode.c', 'container.c', 'analyze.c', 'emit.c', 'keys.c',
        'crypto/aes.c', 'crypto/cmac.c', 'crypto/kirk.c', 'crypto/sha1.c']


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


SEEDS_V1 = HERE / 'seeds_v1'   # the recompiler version the function seeds were made with (2026-10-06)


def tools(cc, work):
    """The recompiler's two front ends, built from our sources (x86 Windows, zig cc). The seeds come from the
    older recompiler (seeds_v1: its pointer-seed scan finds 9498 seeds in BOOT.BIN, today's finds none), the
    code from today's (repo/tools/allegrexrecomp), as bringup/generated was made."""
    work.mkdir(parents=True, exist_ok=True)
    out = {}
    for name, main, src in (('seeds', ROOT / 'common_seeds.c', SEEDS_V1), ('emit', ROOT / 'analysis_compare.c', RECOMP)):
        exe = work / (name + '.exe')
        subprocess.run([str(cc), 'cc', '-target', 'x86_64-windows-gnu', '-mcpu=baseline', '-std=c11', '-O2',   # any 64-bit PC (2026-11-25: zig's default is this PC's own CPU, AVX-512)
                        '-I' + str(src), '-I' + str(ROOT / 'repo/include'),
                        *[str(src / c) for c in CORE], str(main), '-o', str(exe)], check=True)
        out[name] = exe
    return out


def boot_bin(iso, dst):
    with open(iso, 'rb') as f:
        e = next(x for x in iso_files(f) if x['path'].upper() == '/PSP_GAME/SYSDIR/BOOT.BIN')
        f.seek(e['offset'])
        data = f.read(e['size'])
    dst.write_bytes(data)
    return dst


def split(gen):
    """bringup_check.py's transform: pc stores, probe ticks, 256 functions a batch. Read as UTF-8 (bringup_check.py
    read it in the Windows code page: one comment's dash in the last batch differs from bringup/generated, no code)."""
    code = (gen / 'sho_funcs.c').read_text(encoding='utf-8')
    code = re.sub(r'^(\s*)/\* ([0-9A-F]{8})  ',
                  lambda m: f'{m[1]}psp_cpu.pc = 0x{m[2]}u;\n{m[0]}', code, flags=re.M)
    code = re.sub(r'PSP_MARK\((0x[0-9A-F]+u)\);',
                  r'PSP_MARK(\1); origins_probe_tick(\1);', code)
    parts = re.split(r'(?=^/\* -+\n \* psp_func_[0-9A-F]+|^void psp_recomp_register\()', code, flags=re.M)
    preamble = parts[0] + '\nvoid origins_probe_tick(uint32_t);\n'
    bodies = parts[1:]
    declarations = ''.join(f'void {name}(void);\n' for name in
                           re.findall(r'^void (psp_(?:func|at)_[0-9A-F]+)\(void\)', code, re.M))
    n = 0
    for i, start in enumerate(range(0, len(bodies), 256)):
        chunk = ''.join(bodies[start:start + 256])
        (gen / f'batch-{i:03}.c').write_bytes((preamble + (declarations if 'void psp_recomp_register(' in chunk else '') + chunk).encode())
        n += 1
    return n


def geometry(gen, opt):
    """prepare_geometry.py's text step (the build compiles it): batch-032.c with the eight audited VFPU
    sequences of 08971324 as sho_geometry_classify() calls -> optimization/batch-032-geometry.c."""
    opt.mkdir(parents=True, exist_ok=True)
    text = (gen / 'batch-032.c').read_text(encoding='utf-8')
    start = text.index('static void psp_body_08971324(')
    end = text.index('void psp_func_08971324(', start)
    body = text[start:end]
    pattern = re.compile(r'    psp_cpu.pc = (0x[0-9A-F]+u);\n    /\*[^\n]+\*/\n    psp_vdot\(12, 16, 0, 3\);.*?    psp_vf2i\(14, 14, 3, 0, 1\);', re.S)
    matches = list(pattern.finditer(body)); assert len(matches) == 8
    ref = []
    def replace(m):
        block = m.group(0)
        assert 'L_' not in block and 'goto' not in block
        ops = re.findall(r'    (psp_v\w+\([^;]*;)', block)
        if not ref: ref.append(ops)
        assert ops == ref[0] and len(ops) == 26
        final = re.findall(r'psp_cpu.pc = (0x[0-9A-F]+u);', block)[-1]
        return f'    psp_cpu.pc = {m.group(1)};\n    sho_geometry_classify();\n    psp_cpu.pc = {final};'
    body = pattern.sub(replace, body)
    # prepare_geometry.py wrote it with Path.write_text on Windows: CRLF line ends (kept, so the file matches)
    (opt / 'batch-032-geometry.c').write_bytes(('#include "geometry_exact.h"\n' + text[:start] + body + text[end:]).replace('\n', '\r\n').encode('utf-8'))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iso', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--cc', help='zig.exe: build the recompiler from our sources')
    ap.add_argument('--tools', help="builder (2026-11-25): the recompiler's front ends prebuilt (seeds.exe, emit.exe): no sources")
    ap.add_argument('--compare')
    a = ap.parse_args()
    if not a.cc and not a.tools: ap.error('--cc or --tools')
    out = Path(a.out)
    gen, inputs = out / 'generated', out / 'inputs'
    gen.mkdir(parents=True, exist_ok=True); inputs.mkdir(parents=True, exist_ok=True)
    t = {n: Path(a.tools) / (n + '.exe') for n in ('seeds', 'emit')} if a.tools else tools(Path(a.cc), out / 'tools')
    boot = boot_bin(a.iso, inputs / 'BOOT.BIN')
    fixed = inputs / 'BOOT.fixed.elf'
    relocate(boot, fixed)
    seeds = inputs / 'common-seeds.bin'
    subprocess.run([str(t['seeds']), str(fixed), str(seeds)], check=True)
    subprocess.run([str(t['emit']), str(fixed), str(seeds), str(gen), 'emit'], check=True)
    batches = split(gen)
    geometry(gen, out / 'optimization')
    report = {'geometry_sha256': sha(out / 'optimization/batch-032-geometry.c'),'iso_sha256': sha(a.iso), 'boot_bin_sha256': sha(boot), 'boot_fixed_sha256': sha(fixed),
              'seeds_sha256': sha(seeds), 'batches': batches,
              'files': {p.name: sha(p) for p in sorted(gen.iterdir()) if p.is_file()}}
    if a.compare:
        ref = Path(a.compare)
        names = sorted(set(report['files']) | {p.name for p in ref.iterdir() if p.is_file()})
        diff = [n for n in names if not (ref / n).is_file() or n not in report['files'] or sha(ref / n) != report['files'][n]]
        report['compare'] = {'with': str(ref), 'files': len(names), 'different': diff}
        print('compare: %d files, %d different %s' % (len(names), len(diff), diff[:10]))
    (out / 'game-code-report.json').write_text(json.dumps(report, indent=1) + '\n', encoding='utf-8')
    print('batches', batches, 'boot', report['boot_bin_sha256'][:12], 'fixed', report['boot_fixed_sha256'][:12])


if __name__ == '__main__':
    main()
