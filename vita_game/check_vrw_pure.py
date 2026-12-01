"""Build gate for the Vita RenderWare driver: no emulation in the driver, checked, not judged.
Rules: VRW_RULES_RU.md. Hash-pinned (vrw_pinned.sha256).

What must NOT be in the driver:
  1. MIPS context: registers (r_a0.., r_v0), PC, PSP_ENTER, calls into guest code.
  2. GE: display lists, GE commands, the GE queue, sceGu.
  3. PSP memory: psp_* runtime, PSP addresses in any notation.
  4. HLE wrappers of PSP system calls.

Two parts (2026-11-14, the platform split; the game will be ported to other platforms):
  core    vita_game/vrw/      no platform at all: besides the rules above, no Sony name (sce*,
                              Sce*, SCE_*), no <psp2/...> header; it calls libc, the compiler's
                              helpers and the backend interface vrw_backend.h (vrwb_*) only.
  backend vita_game/vrw_gxm/  the Vita's GXM backend: the Vita SDK is allowed, every PSP rule
                              above still holds; it calls the SDK, libc, the compiler's helpers,
                              the reviewed vrwp_* platform functions and the core's vrw_job.h.

src [--core] <gcc> <sdk> <dirs (os.pathsep-separated)> <files...>
  - each file is lexed (strings, characters, comments, line splices) and checked for the
    forbidden names; #include may name only the driver's own headers or the Vita SDK's;
  - every integer literal of the driver's text is evaluated in any notation: a PSP address
    value (0x08000000..0x09FFFFFF, PSP video memory 0x04000000..0x041FFFFF, with or without
    the PSP cache bits) fails; token pasting (##) is not allowed;
  - each .c is preprocessed with the driver's flags: every line that comes from the driver's
    files is checked again for the forbidden names (macros), and every file it pulls in must
    be the driver's or the SDK's.
obj [--core | --backend] <nm> <sdk> <objects...>
  - every undefined symbol must be: a function of the SDK's stub libraries (looked up in
    them, not matched by name), a listed libc function, a listed ARM EABI compiler helper
    (division, 64-bit shifts and conversions, stack guard: by exact name, no prefix), one of
    the ten reviewed vrwp_* platform functions, or a symbol the driver objects define.

What no machine check can see: a PSP rule written as ordinary code under a neutral name
(for example "round to a power of two up to 512"). That is what the hand review and the
independent audit after every step are for."""
import os
import re
import subprocess
import sys

FORBIDDEN = [
    (r'\bpsp_\w+', 'PSP runtime (memory / guest calls / hooks)'),
    (r'\bPSP_\w+', 'PSP runtime macro'),
    (r'psprecomp', 'PSP runtime header'),
    (r'\bhle\w*|\bHLE\w*', 'HLE layer'),
    (r'\br_(a[0-3]|v[01]|sp|ra|gp|t\d|s\d)\b', 'MIPS register'),
    (r'\bmips\w*|\bMIPS\w*', 'MIPS'),
    (r'\bsceGu\w*|\bge_\w+|\b\w+_ge_\w*|\bGE_\w+', 'GE'),
    (r'\bguest\w*', 'guest code / memory'),
]
LIBC = {'memcpy', 'memset', 'memmove', 'memcmp', 'strlen', 'strcmp', 'strncmp', 'strcpy', 'strncpy', 'snprintf', 'fprintf', 'printf',
        'fwrite', 'fputs', 'fputc', 'putchar', 'puts', '_impure_ptr', 'abort',
        'sqrtf', 'floorf', 'ceilf', 'fabsf', 'sinf', 'cosf', 'tanf', 'atan2f', 'powf', 'sqrt', 'floor', 'ceil', 'fabs'}
# the compiler's helpers, by exact name (a prefix would let any function named __gnu_* or
# __aeabi_* through)
RUNTIME = {'__aeabi_uidiv', '__aeabi_uidivmod', '__aeabi_idiv', '__aeabi_idivmod', '__aeabi_uldivmod', '__aeabi_ldivmod',
           '__aeabi_idiv0', '__aeabi_ldiv0', '__aeabi_lmul', '__aeabi_llsl', '__aeabi_llsr', '__aeabi_lasr', '__aeabi_lcmp', '__aeabi_ulcmp',
           '__aeabi_ul2d', '__aeabi_l2d', '__aeabi_ul2f', '__aeabi_l2f', '__aeabi_d2ulz', '__aeabi_d2lz', '__aeabi_f2ulz', '__aeabi_f2lz',
           '__aeabi_memcpy', '__aeabi_memcpy4', '__aeabi_memcpy8', '__aeabi_memmove', '__aeabi_memmove4', '__aeabi_memmove8',
           '__aeabi_memset', '__aeabi_memset4', '__aeabi_memset8', '__aeabi_memclr', '__aeabi_memclr4', '__aeabi_memclr8',
           '__stack_chk_fail', '__stack_chk_guard'}
PLATFORM = {'vrwp_context', 'vrwp_patcher', 'vrwp_compile', 'vrwp_present', 'vrwp_present_wait', 'vrwp_target', 'vrwp_target_done',
            'vrwp_jpeg_size', 'vrwp_jpeg_decode', 'vrwp_jpeg_free',
            'vrwp_show_side', 'vrwp_publish', 'vrwp_shown'}   # vrw185: vrwp_present in two halves
# the core: no platform name at all
CORE_FORBIDDEN = [
    (r'\bsce\w*|\bSce\w*|\bSCE_\w*', 'platform (Sony) name in the platform-free core'),
    (r'psp2', 'platform (Vita SDK) in the platform-free core'),
]
# what the core may call outside itself: the backend interface (vrw_backend.h)
BACKEND = {'vrwb_time_us', 'vrwb_sleep_us', 'vrwb_mem_alloc', 'vrwb_mem_free', 'vrwb_texture_init', 'vrwb_texture_copy_bytes',
           'vrwb_texture_copy', 'vrwb_texture_sampler', 'vrwb_texture_info', 'vrwb_present', 'vrwb_present_wait', 'vrwb_report',
           'vrwb_jpeg_size', 'vrwb_jpeg_decode', 'vrwb_jpeg_free',
           'vrwb_fx_target_view',   # vrw48: a rectangle of an effect target as a texture
           # vrw171: the driver queue's recorder thread (vrw_mesh.c)
           'vrwb_worker_start', 'vrwb_worker_wake', 'vrwb_worker_wait', 'vrwb_thread_stack', 'vrwb_backend_thread',
           'vrwb_show_side', 'vrwb_publish', 'vrwb_shown'}   # vrw185: the split builder hands frames over
# what a backend may use of the core (vrw_job.h)
CORE_SHARED = {'vrw_current_job', 'vrw_ab_add', 'vrw_ab_phase'}
# the Vita backend only: heap and files (its overlay, the shader cache) and the SDK modules it
# drives (display, the run-time Cg compiler, files of the shader cache); the core may not
BACKEND_LIBC = {'malloc', 'calloc', 'free', 'fopen', 'fread', 'fwrite', 'fclose'}
BACKEND_SDK = ('sceGxm', 'sceKernel', 'sceClib', 'sceDisplay', 'sceShaccCg', 'sceIo')
INCLUDE_CORE = re.compile(r'#\s*include\s*(<(std\w*\.h|string\.h|stdio\.h|math\.h)>|"(vrw_\w+\.h)")\s*$')
INCLUDE_OK = re.compile(r'#\s*include\s*(<(psp2/[\w/]+\.h|std\w*\.h|string\.h|stdio\.h|math\.h)>|"(vrw_\w+\.h)")\s*$')
INT = re.compile(r'(?<![\w.])(0[xX][0-9a-fA-F]+|0[bB][01]+|0[0-7]*|[1-9][0-9]*)([uUlL]*)(?![\w.])')


def lex_code(text):
    """C text with comments removed and string / character literals blanked (line count kept)."""
    text = text.replace('\\\r\n', '').replace('\\\n', '')
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('/*', i):
            j = text.find('*/', i + 2); j = n if j < 0 else j + 2
            out.append('\n' * text.count('\n', i, j)); i = j
        elif text.startswith('//', i):
            j = text.find('\n', i); i = n if j < 0 else j
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c and text[j] != '\n':
                j += 2 if text[j] == '\\' else 1
            out.append(c + ' ' * max(0, min(j, n) - i - 1) + c); i = j + 1
        else:
            out.append(c); i += 1
    return ''.join(out)


def psp_address(v):
    v &= 0x3FFFFFFF   # the PSP's cache / kernel mirror bits
    return 0x08000000 <= v < 0x0A000000 or 0x04000000 <= v < 0x04200000


def scan(label, code, core=False):
    bad = 0
    for n, line in enumerate(code.split('\n'), 1):
        for rx, why in FORBIDDEN + (CORE_FORBIDDEN if core else []):
            for m in re.finditer(rx, line):
                print('VRW_PURE %s:%d %s: %s' % (label, n, why, m.group(0))); bad += 1
    return bad


def literals(label, code):
    """every integer literal of the driver's own text, in any notation: no PSP address values
    (checked before preprocessing: SDK macros expand to their own constants)"""
    bad = 0
    for m in INT.finditer(code):
        s = m.group(1)
        v = int(s, 8) if re.fullmatch(r'0[0-7]+', s) else int(s, 0)
        if v >= 0x04000000 and psp_address(v):
            print('VRW_PURE %s: PSP address value %s = 0x%08X' % (label, m.group(0), v)); bad += 1
    return bad


def check_sources(gcc, sdk, dirs, paths, core=False):
    bad = 0
    dirs = [os.path.normcase(os.path.realpath(d)) for d in dirs.split(os.pathsep) if d]; sdk = os.path.normcase(os.path.realpath(sdk))
    include_ok = INCLUDE_CORE if core else INCLUDE_OK
    for p in paths:
        raw = open(p, encoding='utf-8', errors='replace').read()
        code = lex_code(raw)
        bad += scan(p, code, core)
        bad += literals(p, code)
        lines = raw.replace('\\\r\n', '').replace('\\\n', '').split('\n')
        for n, line in enumerate(code.split('\n'), 1):
            if '##' in line:
                print('VRW_PURE %s:%d token pasting (##) not allowed' % (p, n)); bad += 1
            if re.match(r'\s*#\s*include', line) and not include_ok.match(lines[n - 1].strip()):
                print('VRW_PURE %s:%d include not allowed: %s' % (p, n, lines[n - 1].strip())); bad += 1
        if not p.endswith('.c'):
            continue
        pre = subprocess.run([gcc, '-E', '-std=gnu11'] + ['-I' + d for d in dirs] + [p], capture_output=True, text=True)
        if pre.returncode:
            print('VRW_PURE %s: preprocessing failed\n%s' % (p, pre.stderr)); bad += 1; continue
        current = None; mine = []
        for line in pre.stdout.split('\n'):
            m = re.match(r'#\s+\d+\s+"([^"]+)"', line)
            if m:
                name = m.group(1)
                if name.startswith('<'):
                    current = None; continue
                f = os.path.normcase(os.path.realpath(name.replace('\\\\', '\\')))
                current = f
                ours = any(inside(f, d) for d in dirs)
                # the core may pull in the SDK's libc headers (stdint, string, stdio), never psp2/
                sdk_ok = inside(f, sdk) and not (core and re.search(r'psp2', name))
                if not (ours or sdk_ok):
                    print('VRW_PURE %s: pulls in a file outside the driver and the SDK: %s' % (p, name)); bad += 1
                continue
            if current and any(inside(current, d) for d in dirs):
                mine.append(line)
        bad += scan(p + ' (preprocessed)', lex_code('\n'.join(mine)), core)
    return bad


def inside(path, folder):
    """path is in folder (whole folder names: vrw_extra is not in vrw)."""
    try:
        return os.path.commonpath([os.path.normcase(os.path.realpath(path)), os.path.normcase(os.path.realpath(folder))]) == os.path.normcase(os.path.realpath(folder))
    except ValueError:   # other drive
        return False


def sdk_functions(nm, sdk):
    names = set()
    lib = os.path.join(sdk, 'arm-vita-eabi', 'lib')
    for f in os.listdir(lib):
        if f.endswith('_stub.a'):
            out = subprocess.run([nm, '--defined-only', os.path.join(lib, f)], capture_output=True, text=True).stdout
            for line in out.splitlines():
                parts = line.split()
                if len(parts) == 3 and parts[1] == 'T' and parts[2].startswith('sce'):
                    names.add(parts[2])
    return names


def check_objects(nm, sdk, objs, part='driver'):
    bad = 0
    sdk_fns = sdk_functions(nm, sdk)
    own = set()
    for o in objs:
        for line in subprocess.run([nm, '--defined-only', o], capture_output=True, text=True, check=True).stdout.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[1] in 'TDBR':
                own.add(parts[2])
    for o in objs:
        out = subprocess.run([nm, '-u', o], capture_output=True, text=True, check=True).stdout.split()
        ext = sorted(s for s in out if s != 'U')
        print('VRW_PURE externals %s: %s' % (o, ' '.join(ext)))
        for s in ext:
            sdk_ok = s.startswith(('sceGxm', 'sceKernel', 'sceClib')) and s in sdk_fns
            if s in own or s in LIBC or s in RUNTIME:
                continue
            if part == 'core' and s in BACKEND:
                continue
            if part == 'backend' and (s in PLATFORM or s in CORE_SHARED or s in BACKEND_LIBC or (s.startswith(BACKEND_SDK) and s in sdk_fns)):
                continue
            if part == 'driver' and (s in PLATFORM or sdk_ok):
                continue
            print('VRW_PURE link %s: not allowed: %s' % (o, s)); bad += 1
    if not sdk_fns:
        print('VRW_PURE: no SDK stub functions found'); bad += 1
    return bad


if __name__ == '__main__':
    mode = sys.argv[1]; args = sys.argv[2:]
    part = 'driver'
    if args and args[0] in ('--core', '--backend'):
        part = args.pop(0)[2:]
    if mode == 'src':
        bad = check_sources(args[0], args[1], args[2], args[3:], part == 'core')
    else:
        bad = check_objects(args[0], args[1], args[2:], part)
    print('VRW_PURE %s: %d violation(s)' % (mode, bad))
    sys.exit(1 if bad else 0)
