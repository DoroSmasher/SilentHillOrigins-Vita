"""Claude 309: hand the game's sound to the native engine (vita_game/sound309.c).

  089409E8 the guest sound thread: marks the engine live, then every 5 ms
           feeds a cutscene's IStream track to the engine (the game's IStream
           calls are guest code, so they run here)
  08940634 the guest stream loader thread: sleeps (the engine loads tracks)
  0893C164 / 0893C18C "audio::voiceSemaphore" wait/signal: the engine's mutex

With sho_sound309_on = 0 every one runs its generated body."""

SLEEP = '''    for (;;) { r_a0 = 1000000u; psp_hle_call(0xCEADEB47u); }   /* sceKernelDelayThread(1 s) */'''

NATIVE = {
    '089409E8': '''void sho_sound309_start(void);void sho_sound309_pump(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t));
extern int sho_sound309_on;void psp_hle_call(uint32_t nid);
static uint32_t sound309_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) {
    r_a0 = a0; r_a1 = a1; r_a2 = a2; r_ra = 0x089409E8u; psp_cpu.pc = 0x089409E8u;
    psp_dispatch(fn);
    return r_v0;
}
void psp_func_089409E8(void) {
    if (!sho_sound309_on) { psp_body_089409E8(0x089409E8u); return; }
    PSP_ENTER(0x089409E8u);
    sho_sound309_start();
    for (;;) { sho_sound309_pump(sound309_call); r_a0 = 5000u; psp_hle_call(0xCEADEB47u); }   /* sceKernelDelayThread(5 ms) */
}
''',
    '08940634': '''extern int sho_sound309_on;void psp_hle_call(uint32_t nid);
void psp_func_08940634(void) {
    if (!sho_sound309_on) { psp_body_08940634(0x08940634u); return; }
    PSP_ENTER(0x08940634u);
''' + SLEEP + '''
}
''',
    '0893C164': '''void sho_sound309_voice_lock(void);extern int sho_sound309_on;
void psp_func_0893C164(void) {
    if (!sho_sound309_on) { psp_body_0893C164(0x0893C164u); return; }
    PSP_ENTER(0x0893C164u);
    sho_sound309_voice_lock(); r_v0 = 0;
}
''',
    '0893C18C': '''void sho_sound309_voice_unlock(void);extern int sho_sound309_on;
void psp_func_0893C18C(void) {
    if (!sho_sound309_on) { psp_body_0893C18C(0x0893C18Cu); return; }
    PSP_ENTER(0x0893C18Cu);
    sho_sound309_voice_unlock(); r_v0 = 0;
}
''',
}


def prepare(source):
    for a, code in NATIVE.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if w in source:
            assert source.count(w) == 1, a
            source = source.replace(w, code)
    return source
