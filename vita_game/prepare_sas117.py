"""Claude 117: exact speed-up of the SAS mixer (repo/src/hle/sascore.c).

__sceSasCoreWithMix runs ~172 times a second whatever the frame rate and
took ~6.4% of the main core in the c15 truck profile. These rewrites keep
every output sample and every voice state bit-identical (differential test
vita_game/test_sas117.py runs the original and this copy side by side):

- shr_floor(x, n): floor of x / 2^n, written with branches and a negation.
  GCC defines >> on a negative signed value as an arithmetic shift, which
  IS the floor, for every int64 x including INT64_MIN.
- ceil_frac(d, f) = ceil(d*f / 4096): d is a difference of two int16
  samples (|d| <= 65535) and f < 4096, so d*f fits in 32 bits; the 64-bit
  path is kept for anything else.
- mix_normal: s is bounded by 2^16 after the envelope (|s| <= 32768 times
  env>>18 < 2^13, >> 12) and |vol| <= 0x1000 (SetVolume), so s*vol < 2^29
  fits in 32 bits; the 64-bit accumulation is unchanged.
- decode_block: the 16-byte VAG block is fetched with one
  psp_mem_read_block (same profile_ptr access path as psp_read8) instead of
  16 calls; if the block read is refused, the original byte reads run.
- mix_to_guest (output mode 0): the guest buffer is read once and written
  once with psp_mem_read_block/psp_mem_write_block (same access path and
  write marking as psp_read16/psp_write16; sample i is read before it is
  written, as before). If either block access is refused, the original
  per-sample loop runs.
Everything else (envelopes, fades, reverb, noise, waves) is untouched.
"""

def rep(s, old, new, count=1):
    assert s.count(old) == count, (old[:80], s.count(old))
    return s.replace(old, new)


def prepare(s):
    s = rep(s, '''static int64_t shr_floor(int64_t x, int n) {
    return x >= 0 ? (x >> n) : -((-x - 1) >> n) - 1;
}''', '''static int64_t shr_floor(int64_t x, int n) {
    /* Claude 117: GCC's >> on signed values is arithmetic, i.e. the floor. */
    return x >> n;
}''')
    s = rep(s, '''static int32_t ceil_frac(int32_t d, uint32_t f) {
    return (int32_t)-shr_floor(-(int64_t)d * (int64_t)f, 12);
}''', '''static int32_t ceil_frac(int32_t d, uint32_t f) {
    /* Claude 117: |d| <= 65535 and f < 4096 keep d*f inside 32 bits. */
    if ((uint32_t)(d + 65535) <= 131070u && f < 4096u) return -((-(d * (int32_t)f)) >> 12);
    return (int32_t)-shr_floor(-(int64_t)d * (int64_t)f, 12);
}''')
    s = rep(s, '''    s = (s * (v->env >> 18)) >> 12;
    mix[0][i] += shr_floor((int64_t)s * v->vol_l,  12);
    mix[1][i] += shr_floor((int64_t)s * v->vol_r,  12);
    mix[2][i] += shr_floor((int64_t)s * v->vol_el, 12);
    mix[3][i] += shr_floor((int64_t)s * v->vol_er, 12);''', '''    s = (s * (v->env >> 18)) >> 12;
    /* Claude 117: |s| < 2^17 here and |vol| <= 0x1000: products fit 32 bits. */
    mix[0][i] += (s * (int32_t)v->vol_l)  >> 12;
    mix[1][i] += (s * (int32_t)v->vol_r)  >> 12;
    mix[2][i] += (s * (int32_t)v->vol_el) >> 12;
    mix[3][i] += (s * (int32_t)v->vol_er) >> 12;''')
    s = rep(s, '''    int shift  = hdr & 0x0F;
    int filter = (hdr >> 4) & 0x0F;      /* all sixteen are real; see VAG_W */

    for (int i = 0; i < 28; i++) {
        uint8_t byte = psp_read8(at + 2 + (uint32_t)(i / 2));''', '''    int shift  = hdr & 0x0F;
    int filter = (hdr >> 4) & 0x0F;      /* all sixteen are real; see VAG_W */

    /* Claude 117: the 14 data bytes in one block read; byte reads if refused. */
    uint8_t blk[14];
    const int blk_ok = psp_mem_read_block(blk, at + 2, 14) == 0;
    for (int i = 0; i < 28; i++) {
        uint8_t byte = blk_ok ? blk[i / 2] : psp_read8(at + 2 + (uint32_t)(i / 2));''')
    s = rep(s, '''        for (uint32_t i = 0; i < samples; i++) {
            if (v->start_delay > 0) { v->start_delay--; continue; }
''', '''        /* Claude 117: the sample loop works on a local copy of the voice (no
         * helper it calls touches g_voice), so its fields can live in
         * registers instead of being reloaded around every mix store. */
        sas_voice lv = *v;
        sas_voice *const gv = v;
        v = &lv;
        for (uint32_t i = 0; i < samples; i++) {
            if (v->start_delay > 0) { v->start_delay--; continue; }
''')
    s = rep(s, '''            advance_source(v);
        }
    }
}
''', '''            advance_source(v);
        }
        *gv = lv;
    }
}
''')
    s = rep(s, '''    rev_render(l, r, el, er, n);
    for (uint32_t i = 0; i < n; i++) {''', '''    rev_render(l, r, el, er, n);
    {   /* Claude 117: one block read and one block write of the guest buffer. */
        int16_t io[SAS_MAX_GRAIN * 2];
        if (!add || psp_mem_read_block(io, out_addr, n * 4u) == 0) {
            for (uint32_t i = 0; i < n; i++) {
                int32_t sl = clamp16(l[i]), sr = clamp16(r[i]);
                if (add) {
                    sl = clamp16(sl + ((io[i * 2]     * mix_l) >> 12));
                    sr = clamp16(sr + ((io[i * 2 + 1] * mix_r) >> 12));
                }
                io[i * 2] = (int16_t)sl; io[i * 2 + 1] = (int16_t)sr;
                if (sl || sr) g_samples_nonzero++;
            }
            if (psp_mem_write_block(out_addr, io, n * 4u) == 0) { g_frames_rendered++; return; }
            /* refused: undo the count and take the original path */
            for (uint32_t i = 0; i < n; i++) if (io[i * 2] || io[i * 2 + 1]) g_samples_nonzero--;
        }
    }
    for (uint32_t i = 0; i < n; i++) {''')
    return s


if __name__ == '__main__':
    import sys
    from pathlib import Path
    src = Path(sys.argv[1]).read_text(encoding='utf-8')
    Path(sys.argv[2]).write_text(prepare(src), encoding='utf-8')
