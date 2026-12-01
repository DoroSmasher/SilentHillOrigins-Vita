"""Claude 118: SAS voices rendered on worker threads inside the synchronous
__sceSasCore / __sceSasCoreWithMix call (applied on top of prepare_sas117).

The call stays synchronous and keeps the guest run token: the caller resolves
every guest span a voice can read, hands whole voices (key-on with its re-key
fade, key-off, pause fade, the sample loop) to persistent workers, renders a
share itself, joins, sums the private int64 channels and then runs the
existing reverb, guest output and struct mirroring on its own thread.

The worker copy of the voice code is GENERATED here from the prepared
sascore.c text, so it cannot drift from the serial code:
- every function that (transitively) reads guest memory is copied with a
  `_w` suffix and an extra `const uint8_t *h` argument, the host pointer of
  the voice's current source;
- the only two guest reads (decode_block's VAG block, pcm_at's sample) are
  rewritten to read through `h`;
- render()'s per-voice body becomes sas118_voice_w(), switching `h` to the
  pending source right after restart_source();
- the generated text is checked to contain no psp_* call at all.
The threads, span resolution, dispatch and reduction are in sas_mt118.inc.
"""
import re

from prepare_sas117 import prepare as prepare117

# Functions reading guest memory, directly or through one another, in source order.
MEMORY_FUNCS = ['decode_block', 'pcm_at', 'pcm_fetch', 'vag_stream_next', 'vag_read_nxt',
                'vag_fetch', 'vag_advance', 'fetch_sample', 'advance_source', 'window_sample',
                'rekey_fade', 'pause_fade']


INLINE_FUNCS = ['clamp16', 'shr_floor', 'curve_step', 'end_voice', 'step_envelope', 'ceil_frac',
                'pcm_next', 'pcm_at', 'pcm_pitch', 'pcm_fetch', 'pcm_advance', 'vag_stream_next',
                'vag_read_nxt', 'vag_fetch', 'vag_advance', 'noise_advance', 'wave_advance',
                'fetch_sample', 'advance_source', 'mix_normal']


def rep(s, old, new, count=1):
    assert s.count(old) == count, (old[:80], s.count(old))
    return s.replace(old, new)


def function_text(s, name):
    m = re.search(r'^static [^\n]*?\b' + name + r'\(', s, re.M)
    assert m, name
    end = s.index('\n}\n', m.start()) + 3
    return s[m.start():end]


def matching_paren(s, open_at):
    depth = 0
    for i in range(open_at, len(s)):
        if s[i] == '(':
            depth += 1
        elif s[i] == ')':
            depth -= 1
            if depth == 0:
                return i
    raise AssertionError('unbalanced')


def add_host_arg(text):
    """name(...) -> name_w(..., h) for every MEMORY_FUNCS call; definitions get
    `const uint8_t *h`."""
    pattern = re.compile(r'\b(' + '|'.join(MEMORY_FUNCS) + r')\(')
    out, pos = [], 0
    while True:
        m = pattern.search(text, pos)
        if not m:
            out.append(text[pos:])
            return ''.join(out)
        close = matching_paren(text, m.end() - 1)
        line_start = text.rfind('\n', 0, m.start()) + 1
        definition = text[line_start:m.start()].startswith('static ')
        out.append(text[pos:m.start()] + m.group(1) + '_w(' + text[m.end():close] +
                   (', const uint8_t *h)' if definition else ', h)'))
        pos = close + 1


def worker_text(s):
    funcs = []
    for name in MEMORY_FUNCS:
        t = function_text(s, name)
        if name == 'decode_block':
            t = rep(t, 'uint32_t at = v->src.addr + v->pos;', 'const uint8_t *const at = h + v->pos;')
            t = rep(t, 'uint8_t hdr   = psp_read8(at);', 'uint8_t hdr   = at[0];')
            t = rep(t, 'uint8_t flags = psp_read8(at + 1);', 'uint8_t flags = at[1];')
            t = rep(t, 'const int blk_ok = psp_mem_read_block(blk, at + 2, 14) == 0;',
                    'const int blk_ok = (memcpy(blk, at + 2, 14), 1);')
            t = rep(t, 'psp_read8(at + 2 + (uint32_t)(i / 2))', 'at[2 + i / 2]')
        if name == 'pcm_at':
            t = rep(t, '(int16_t)psp_read16(v->src.addr + (uint32_t)i * 2u)',
                    'sas118_rd16(h + (uint32_t)i * 2u)')
        funcs.append(add_host_arg(t))

    r = function_text(s, 'render')
    head = '''    for (uint32_t vi = 0; vi < SAS_VOICES; vi++) {
        sas_voice *v = &g_voice[vi];
'''
    tail = '''            advance_source(v);
        }
        *gv = lv;
    }
}
'''
    assert r.count(head) == 1 and r.endswith(tail), 'render() changed'
    body = r[r.index(head) + len(head):len(r) - len('    }\n}\n')]
    body = rep(body, '            restart_source(v);\n',
               '            restart_source(v);\n            h = hn;   /* Claude 118: the pending source from here on */\n')
    body = add_host_arg(body)
    voice = ('/* render()\'s body for one voice; `continue` leaves the voice as before. */\n'
             'static void sas118_voice_w(int64_t *const mix[4], uint32_t vi, uint32_t samples,\n'
             '                           const uint8_t *h, const uint8_t *hn) {\n'
             '    sas_voice *v = &g_voice[vi];\n'
             '    do {\n' + body + '    } while (0);\n}\n')
    text = ('/* ---- Claude 118: generated worker copy (prepare_sas118.py) ---- */\n'
            'static int32_t sas118_rd16(const uint8_t *p) { int16_t x; memcpy(&x, p, 2); return x; }\n\n' +
            '\n'.join(funcs) + '\n' + voice)
    assert 'psp_' not in text, 'a guest memory helper survived in the worker copy'
    assert 'g_samples_nonzero' not in text and 'g_frames_rendered' not in text
    return text


def prepare(s, inc_text):
    s = prepare117(s)
    # Claude 119: the per-sample helpers of the voice loop inlined (the same
    # code, without a call per sample); decode_block and wave_value stay calls.
    for name in INLINE_FUNCS:
        s, k = re.subn(r'^static ((?:const )?[a-z0-9_]+ )' + name + r'\(',
                       r'static inline __attribute__((always_inline)) \g<1>' + name + '(', s, count=1, flags=re.M)
        assert k == 1, name
    worker = worker_text(s)
    inc_voices, inc_reverb = inc_text.split('/* ==== SAS119 REVERB ==== */\n')
    marker = "/* ---- the caller's struct (see SAS_S_SIZE) -------------------------------- */"
    s = rep(s, marker, worker + '\n' + inc_voices + '\n' + marker)
    rev = function_text(s, 'rev_render')
    s = rep(s, rev, rev + '\n' + inc_reverb)
    s = rep(s, '''    const uint32_t n = g_grain;
    render(l, r, el, er, n);''', '''    const uint32_t n = g_grain;
    {   /* Claude 118: workers, or render() */
        const uint64_t t = s118_us();
        sas118_render(l, r, el, er, n);
        s118_interval.render_all_us += s118_us() - t;
    }''')
    # Claude 119: the serial residual timed by part (PERF SAS118 per_call_us).
    s = rep(s, '''    rev_render(l, r, el, er, n);
    {   /* Claude 117''', '''    const uint64_t s119_t = s118_us();
    if (g_rev.type >= 0) s118_interval.reverb_on++;
    sas119_rev_render(l, r, el, er, n);   /* Claude 119: both sides at once */
    s118_interval.reverb_us += s118_us() - s119_t;
    {   /* Claude 117''')
    for call in ('mix_to_guest(out, 0, 0, 0); s_core(); }',
                 'mix_to_guest(out, 1, (int32_t)psp_arg(2), (int32_t)psp_arg(3)); s_core(); }'):
        s = rep(s, call, call.replace('s_core(); }', '{ const uint64_t t = s118_us(); s_core(); '
                                      's118_interval.core_us += s118_us() - t; } }'))
    # Claude 119: the core's struct snapshot as one block read and one block
    # write of +014..+E18 (the 32 key words patched in, the voices copied to
    # +714, the end flags at +E14) plus the +010 word: the same bytes as the
    # 32 + 448 + 2 word writes, whose untouched bytes are written back with
    # the values just read. Refused: the original word loop.
    s = rep(s, '''static void s_snapshot(void) {
    const uint32_t core = psp_arg(0);
''', '''static void s_snapshot(void) {
    const uint32_t core = psp_arg(0);
    {
        uint8_t img[SAS_S_TAIL + 4u - SAS_S_VOICES];
        if (psp_mem_read_block(img, core + SAS_S_VOICES, sizeof img) == 0) {
            for (uint32_t vi = 0; vi < SAS_VOICES; vi++) {
                const uint32_t key = key_byte(&g_voice[vi]) << 24 | 0x0707u;
                memcpy(img + vi * SAS_S_VOICE + SV_KEY, &key, 4);
            }
            const uint32_t ends = end_flags();
            memcpy(img + (SAS_S_COPY - SAS_S_VOICES), img, SAS_VOICES * SAS_S_VOICE);
            memcpy(img + (SAS_S_TAIL - SAS_S_VOICES), &ends, 4);
            if (psp_mem_write_block(core + SAS_S_VOICES, img, sizeof img) == 0) {
                psp_write32(core + 0x010u, ends);
                return;
            }
        }
    }
''')
    # The whole render-and-write call timed for PERF SAS118.
    body = function_text(s, 'mix_to_guest')
    s = rep(s, body, body.replace('static void mix_to_guest(', 'static void mix_to_guest_body(', 1) + '''
static void mix_to_guest(uint32_t out_addr, int add, int32_t mix_l, int32_t mix_r) {
    const uint64_t t0 = s118_us();
    mix_to_guest_body(out_addr, add, mix_l, mix_r);
    s118_interval.total_us += s118_us() - t0;
    s118_maybe_report();
}
''')
    return s


if __name__ == '__main__':
    import sys
    from pathlib import Path
    src = Path(sys.argv[1]).read_text(encoding='utf-8')
    inc = Path(sys.argv[2]).read_text(encoding='utf-8')
    Path(sys.argv[3]).write_text(prepare(src, inc), encoding='utf-8')
