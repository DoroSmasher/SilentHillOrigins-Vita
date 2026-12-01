"""Build gate: the hand-written code may not grow its dependence on the PSP. Hash-pinned.

Every hand-written source under vita_game/ (*.c, *.h, *.inc, *.cg, *.py, *.cpp, *.cc, *.hpp,
*.S, *.s, any letter case; not vita_game/tests, vita_game/third_party, vita_game/bench) is
scanned for PSP tokens:
  - any psp_* / PSP_* name (guest memory, guest calls, guest function bodies, the PSP runtime);
  - the MIPS registers r_a0.., r_v0.., r_sp...;
  - every 8-hex-digit number that is a PSP code/data address (0x08000000..0x09FFFFFF, with or
    without the cache bits, with or without 0x as the generator tables write them): a new
    call into the game through a local helper (call(), rd32() ...) still adds its address.
Line splices (backslash-newline) are joined first; C comments are not counted; Python is
counted as written (its templates generate C).

guest_baseline.json holds the count per file; it may not be above the committed one (git
HEAD) unless an approval covers it. A file above its baseline fails the build, unless
guest_approved.txt (hash-pinned: a new line needs approval) has the line
"<from> <to> <path> <reason>" with <from> = the file's committed baseline and <to> = its
count: an approval is one step from one number to another, it does not stay as a ceiling.
A file whose count went down gets the lower number as its new baseline.

What this gate can not see (it counts words, it does not analyse code): an address computed
by arithmetic, an address taken from a game table, more reads/writes through helpers that
already exist, generated output. Those are for the hand review and the independent audit.

The generated code (bringup/.../generated/batch-*.c, recompiled from the PSP executable) is
not scanned: it is MIPS by definition, the starting point the port shrinks.

python check_guest_growth.py <repo root>         check (and lower the baseline)
python check_guest_growth.py <repo root> --init  write the baseline from the current tree"""
import json
import os
import re
import subprocess
import sys

TOKEN = re.compile(r'\bpsp_\w+|\bPSP_\w+|\br_(?:a[0-3]|v[01]|sp|ra|gp|fp|at|k[01]|hi|lo|t\d|s\d|f\d+)\b')
ADDR = re.compile(r'(?<![\w.])(?:0[xX])?([0-9a-fA-F]{8})[uUlL]*(?![\w.])')
EXT = ('.c', '.h', '.inc', '.cg', '.py', '.cpp', '.cc', '.hpp', '.s')
SKIP = {'vita_game/tests', 'vita_game/third_party', 'vita_game/bench'}
SELF = {'vita_game/check_guest_growth.py', 'vita_game/check_vrw_pure.py'}   # they name the tokens they look for
BASELINE = 'vita_game/guest_baseline.json'


def strip_c_comments(text):
    out, i, n = [], 0, len(text)
    while i < n:
        if text.startswith('/*', i):
            j = text.find('*/', i + 2); i = n if j < 0 else j + 2
        elif text.startswith('//', i):
            j = text.find('\n', i); i = n if j < 0 else j
        elif text[i] in '"\'':
            q = text[i]; j = i + 1
            while j < n and text[j] != q and text[j] != '\n':
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1]); i = j + 1
        else:
            out.append(text[i]); i += 1
    return ''.join(out)


def psp_address(h):
    v = int(h, 16) & 0x3FFFFFFF   # the PSP's cache / kernel mirror bits
    return 0x08000000 <= v < 0x0A000000


def count_text(text, python):
    text = text.replace('\\\r\n', '').replace('\\\n', '')
    if not python:
        text = strip_c_comments(text)
    return len(TOKEN.findall(text)) + sum(1 for m in ADDR.finditer(text) if psp_address(m.group(1)))


def scan(root):
    counts = {}
    for d, dirs, files in os.walk(os.path.join(root, 'vita_game')):
        rel = os.path.relpath(d, root).replace('\\', '/')
        dirs[:] = sorted(x for x in dirs if rel + '/' + x not in SKIP and x != '__pycache__')
        for f in sorted(files):
            path = rel + '/' + f
            if f.lower().endswith(EXT) and path not in SELF:
                text = open(os.path.join(d, f), encoding='utf-8', errors='replace').read()
                counts[path] = count_text(text, f.lower().endswith('.py'))
    return counts


def approvals(root):
    steps = {}
    for line in open(os.path.join(root, 'vita_game', 'guest_approved.txt'), encoding='utf-8').read().splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        parts = line.split(None, 3)
        if len(parts) < 4:
            raise SystemExit('GUEST_GROWTH: approval without a reason: ' + line)
        steps.setdefault(parts[2], set()).add((int(parts[0]), int(parts[1])))
    return steps


def committed_baseline(root):
    r = subprocess.run(['git', '-C', root, 'show', 'HEAD:' + BASELINE], capture_output=True)
    return json.loads(r.stdout.decode('utf-8')) if r.returncode == 0 else None


def main(root, init):
    bpath = os.path.join(root, BASELINE)
    now = scan(root)
    if init:
        json.dump(now, open(bpath, 'w', encoding='utf-8'), indent=1, sort_keys=True)
        print('GUEST_GROWTH baseline written: %d files, %d tokens' % (len(now), sum(now.values())))
        return 0
    base = json.load(open(bpath, encoding='utf-8'))
    head = committed_baseline(root)
    ok = approvals(root)
    bad = []
    if head is None:
        bad.append('no committed guest_baseline.json')
        head = base
    for f, b in sorted(base.items()):   # the working baseline may not be raised past the committed one by hand
        h = head.get(f, 0)
        if b > h and (h, b) not in ok.get(f, set()):
            bad.append('%s: guest_baseline.json raised %d -> %d without approval' % (f, h, b))
    lowered, raised = [], []
    for f, n in sorted(now.items()):
        h = min(head.get(f, 0), base.get(f, 0)) if f in head else base.get(f, 0)
        if n > h:
            if (h, n) in ok.get(f, set()):
                raised.append((f, h, n)); base[f] = n
            else:
                bad.append('%s: %d -> %d PSP tokens (no approval "%d %d %s ...")' % (f, h, n, h, n, f))
        elif n < base.get(f, 0):
            lowered.append((f, base.get(f, 0), n)); base[f] = n
    for f in [f for f in base if f not in now]:
        lowered.append((f, base[f], 0)); del base[f]
    for f, h, n in raised:
        print('GUEST_GROWTH approved: %s %d -> %d (guest_approved.txt)' % (f, h, n))
    for f, b, n in lowered:
        print('GUEST_GROWTH lower: %s %d -> %d' % (f, b, n))
    for b in bad:
        print('GUEST_GROWTH NEW PSP DEPENDENCE: ' + b)
    if bad:
        print('GUEST_GROWTH: %d problem(s); every growth needs approval in guest_approved.txt' % len(bad))
        return 1
    if lowered or raised:
        json.dump(base, open(bpath, 'w', encoding='utf-8'), indent=1, sort_keys=True)
    print('GUEST_GROWTH ok: %d files, %d PSP tokens in hand-written code' % (len(now), sum(now.values())))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1], '--init' in sys.argv[2:]))
