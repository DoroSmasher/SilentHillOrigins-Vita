"""Claude 118: differential test of the SAS voice workers (prepare_sas118.py)
against the original sascore.c, on the SAS 117 fixture (tests/sas117_*.c).

    python test_sas118.py [sequences] [mode] [min_voices] [enabled]
"""
import subprocess, sys
from build import ROOT, OUT
from prepare_sas118 import prepare
folder = OUT / 'sas-118'; folder.mkdir(exist_ok=True)
zig = ROOT.parent / 'silent-hill-origins-2x/native-port/psprecomp-check/tools/zig-x86_64-windows-0.15.2/zig.exe'
original = ROOT / 'repo/src/hle/sascore.c'
prepared = folder / 'sascore-118.c'
prepared.write_text(prepare(original.read_text(encoding='utf-8'),
                            (ROOT / 'vita_game/sas_mt118.inc').read_text(encoding='utf-8')), encoding='utf-8')
inc = ['-I' + str(ROOT / 'repo/include/psprecomp'), '-I' + str(ROOT / 'repo/include'), '-I' + str(ROOT / 'repo/src/hle')]
flags = ['-O2', '-UNDEBUG', '-fwrapv', '-Wall', '-Wno-unused-function', '-DSAS118', '-DSAS118_FAULTS']
objs = []
for side, src in (('ref', original), ('new', prepared)):
    o = folder / f'{side}.o'
    subprocess.run([str(zig), 'cc', *flags, *inc, f'-DSIDE={side}', f'-DSAS_SRC="{src.as_posix()}"', '-c',
                    str(ROOT / 'vita_game/tests/sas117_side.c'), '-o', str(o)], check=True)
    objs.append(str(o))
exe = folder / 'test.exe'
subprocess.run([str(zig), 'cc', *flags, *inc, str(ROOT / 'vita_game/tests/sas117_test.c'), *objs, '-o', str(exe)], check=True)
r = subprocess.run([str(exe), *(sys.argv[1:] or ['400'])], capture_output=True, text=True)
print(r.stdout + r.stderr); assert r.returncode == 0
