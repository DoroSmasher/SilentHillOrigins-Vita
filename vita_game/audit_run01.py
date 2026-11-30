"""Read-only audit of delivered 00.01; optionally relink a separate diagnostic ELF.

Never packages, deploys or replaces the delivered game. A candidate ELF proves
link resolution only, not execution/TLS isolation on the device.
"""
from pathlib import Path
import os
import argparse, hashlib, json, re, subprocess

ROOT = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get('SHO_VITASDK', str(ROOT / 'tools/vita-native/vitasdk'))).resolve()   # builder: --sdk
BUILD = ROOT / 'bringup/vita-game'


def tool(name, *args):
    result = subprocess.run([str(SDK / 'bin' / (name + '.exe')), *map(str, args)],
                            cwd=ROOT, capture_output=True)
    if result.returncode:
        raise RuntimeError(result.stderr.decode('utf-8', errors='replace'))
    return result.stdout.decode('utf-8', errors='replace').replace('\r\n', '\n')


def audit_binary(elf, target):
    target.mkdir(exist_ok=True)
    symbols = tool('arm-vita-eabi-nm', elf)
    (target / 'symbols.txt').write_text(symbols, encoding='utf-8')
    functions = {}
    for name in ('__gthread_active_p', '__emutls_get_address',
                 '__gthread_once.constprop.0.isra.0', 'psp_sched_current',
                 'pthread_setup', 'thread_main'):
        match = re.search(r'^([0-9a-fA-F]+) [tT] ' + re.escape(name) + r'$', symbols, re.M)
        if not match:
            continue
        address = int(match[1], 16)
        all_addresses = sorted(set(int(x, 16) for x in re.findall(
            r'^([0-9a-fA-F]+) [tT] ', symbols, re.M)))
        end = next(x for x in all_addresses if x > address)
        disassembly = tool('arm-vita-eabi-objdump', '-d',
                           '--start-address=' + hex(address), '--stop-address=' + hex(end), elf)
        functions[name] = disassembly
    (target / 'tls-disassembly.txt').write_text('\n'.join(functions.values()), encoding='utf-8')
    unresolved = [n for n in ('pthread_cancel', 'pthread_once')
                  if re.search(r'^\s+w ' + n + r'$', symbols, re.M)]
    active = functions.get('__gthread_active_p', '')
    low = re.search(r'movw\s+r0, #(\d+)', active)
    high = re.search(r'movt\s+r0, #(\d+)', active)
    proxy = (int(low[1]) | int(high[1]) << 16) if low and high else None
    cancel = re.search(r'^([0-9a-fA-F]+) T pthread_cancel$', symbols, re.M)
    # This pattern is specific evidence from this GCC build; do not pretend
    # it is a general ARM evaluator or a runtime TLS self-test.
    constant_zero = bool(re.search(r'movw\s+r0, #0', active) and
                         re.search(r'movt\s+r0, #0', active))
    return {'elf_sha256': hashlib.file_digest(elf.open('rb'), 'sha256').hexdigest(),
            'unresolved_weak_thread_symbols': unresolved,
            'gthread_active_constant_zero': constant_zero,
            'gthread_proxy_matches_pthread_cancel': bool(cancel and proxy == (int(cancel[1],16)|1)),
            'emutls_once_calls_pthread_once': bool(re.search(r'bl\s+[^\n]*<pthread_once>',
                functions.get('__gthread_once.constprop.0.isra.0', ''))),
            'scheduler_calls_emutls': '__emutls_get_address' in functions.get('psp_sched_current', ''),
            'emutls_common_pointer_fallback_present': '[r4, #8]' in functions.get('__emutls_get_address', ''),
            'pthread_startup_constructor_present': 'pthread_init' in functions.get('pthread_setup', ''),
            'hardware_execution_checked': False}


def relink_candidate(target):
    # Recover object order from the original successful link, without invoking
    # compile_all(), asset preparation, source adaptation or VPK packaging.
    link_map = (BUILD / 'sho_native.map').read_text(encoding='utf-8', errors='replace')
    objects = [Path(p) for p in re.findall(r'^LOAD (.+\.o)$', link_map, re.M)
               if str(BUILD).replace('\\', '/') in p.replace('\\', '/')]
    if not objects or not all(p.is_file() for p in objects):
        raise RuntimeError('Cannot recover original object list')
    elf = target / 'thread-symbols-candidate.elf'
    libs = ['pthread', 'SceGxm_stub', 'SceDisplay_stub', 'SceCtrl_stub', 'ScePower_stub',
            'SceLibKernel_stub', 'SceIofilemgr_stub', 'SceKernelModulemgr_stub',
            'SceKernelThreadMgr_stub', 'SceSysmem_stub', 'SceProcessmgr_stub',
            'SceAudio_stub', 'SceJpeg_stub', 'SceShaccCg_stub_weak']
    arguments = [*map(str, objects), '-Wl,--gc-sections',
                 '-Wl,--undefined=sceUserMainThreadStackSize',
                 '-Wl,--undefined=pthread_cancel', '-Wl,--undefined=pthread_once',
                 '-Wl,-q', '-Wl,-T,' + str(BUILD / 'app-vita.ld'),
                 '-Wl,-Map,' + str(target / 'candidate.map'), '-o', str(elf),
                 *['-l' + x for x in libs], '-lm']
    (target / 'candidate-link-arguments.json').write_text(json.dumps(arguments, indent=2), encoding='utf-8')
    output = tool('arm-vita-eabi-gcc', *arguments)
    (target / 'candidate-link.log').write_text(output, encoding='utf-8')
    return elf


def audit_assets(target):
    manifest = json.loads((BUILD / 'assets-manifest.json').read_text(encoding='utf-8'))
    hashes = {}
    groups = {}
    for entry in manifest:
        name = entry['path']
        if not (name.endswith('.pcm') or name.endswith('.mjpg')):
            continue
        source = Path(entry['source'])
        digest = hashes.get(source)
        if digest is None:
            with source.open('rb') as stream:
                digest = hashlib.file_digest(stream, 'sha256').hexdigest()
            hashes[source] = digest
        groups.setdefault((entry['bytes'], digest), []).append(name)
    duplicates = [{'bytes_per_file': size, 'sha256': digest, 'paths': names,
                   'avoidable_unpacked_bytes': size * (len(names) - 1)}
                  for (size, digest), names in groups.items() if len(names) > 1]
    result = {'duplicate_groups': duplicates,
              'avoidable_unpacked_bytes': sum(g['avoidable_unpacked_bytes'] for g in duplicates),
              'note': 'Exact byte duplicates only; no removal or path-table rewriting performed.'}
    (target / 'asset-duplicates.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('--relink-candidate', action='store_true')
    args = parser.parse_args()
    target = args.archive / 'game' / 'binary-audit'
    target.mkdir(exist_ok=True)
    result = {'delivered': audit_binary(BUILD / 'sho_native.elf', target)}
    if args.relink_candidate:
        candidate = relink_candidate(target)
        result['candidate'] = audit_binary(candidate, target / 'candidate')
    duplicates = audit_assets(target)
    result['avoidable_duplicate_asset_bytes'] = duplicates['avoidable_unpacked_bytes']
    (target / 'audit.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result, indent=2))
