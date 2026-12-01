"""Claude 117: differential test of the SAS mixer speed-up (prepare_sas117.py)."""
import subprocess, sys
from build import ROOT, OUT
from prepare_sas117 import prepare
folder = OUT / 'sas-117'; folder.mkdir(exist_ok=True)
zig = ROOT.parent / 'silent-hill-origins-2x/native-port/psprecomp-check/tools/zig-x86_64-windows-0.15.2/zig.exe'
original = ROOT / 'repo/src/hle/sascore.c'
prepared = folder / 'sascore-117.c'
prepared.write_text(prepare(original.read_text(encoding='utf-8')), encoding='utf-8')
inc = ['-I' + str(ROOT / 'repo/include/psprecomp'), '-I' + str(ROOT / 'repo/include'), '-I' + str(ROOT / 'repo/src/hle')]
flags = ['-O2', '-UNDEBUG', '-fwrapv', '-Wall', '-Wno-unused-function']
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
