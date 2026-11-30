"""Vita-only mem.c changes for inline guest RAM access (00.35).

Exports the RAM write-generation table and serial (vita_game/mem_inline.h
stamps them exactly as psp_mem_mark_write does) and maintains two flags that
say when an inline RAM access is equivalent to the runtime function. Every
function that changes one of the conditions recomputes them.
"""


def prepare(source):
    def replace(before, after, count=1):
        nonlocal source
        assert source.count(before) == count, (before, source.count(before))
        source = source.replace(before, after)

    replace('static uint64_t g_ram_write[(PSP_RAM_SIZE + WRITE_GRANULE - 1) / WRITE_GRANULE];',
            'uint64_t g_ram_write[(PSP_RAM_SIZE + WRITE_GRANULE - 1) / WRITE_GRANULE];')
    replace('static uint64_t g_write_serial;',
            'uint64_t g_write_serial;\n'
            'int sho_mem_read_ok, sho_mem_write_ok;   /* see vita_game/mem_inline.h */\n'
            'uint64_t sho_mem_slow_reads, sho_mem_slow_writes;   /* 00.38 diagnostics */\n'
            'static void sho_mem_refresh_inline(void);')

    # Every condition change recomputes the flags.
    replace('''    g_write_observer = observer;
    g_write_watch_lo = 0;
    g_write_watch_hi = UINT32_MAX;
}''', '''    g_write_observer = observer;
    g_write_watch_lo = 0;
    g_write_watch_hi = UINT32_MAX;
    sho_mem_refresh_inline();
}''')
    replace('void psp_mem_watch_write(uint32_t addr) { g_wwatch = addr; g_whits = 0; g_wfilter = 0; }',
            'void psp_mem_watch_write(uint32_t addr) { g_wwatch = addr; g_whits = 0; g_wfilter = 0; sho_mem_refresh_inline(); }')
    replace('''    g_wwatch = addr; g_whits = 0; g_wvalue = val; g_wfilter = 1;
}''', '''    g_wwatch = addr; g_whits = 0; g_wvalue = val; g_wfilter = 1;
    sho_mem_refresh_inline();
}''')
    replace('void psp_mem_watch_arm(int armed) { g_warmed = armed; }',
            'void psp_mem_watch_arm(int armed) { g_warmed = armed; sho_mem_refresh_inline(); }')
    replace('void psp_mem_set_access_barrier(void (*barrier)(uint32_t,uint32_t,int)){g_access_barrier=barrier;g_access_barrier_enabled=0;}',
            'void psp_mem_set_access_barrier(void (*barrier)(uint32_t,uint32_t,int)){g_access_barrier=barrier;g_access_barrier_enabled=0;sho_mem_refresh_inline();}')
    replace('void psp_mem_access_barrier_enable(int enabled){g_access_barrier_enabled=enabled&&g_access_barrier!=NULL;}',
            'void psp_mem_access_barrier_enable(int enabled){g_access_barrier_enabled=enabled&&g_access_barrier!=NULL;sho_mem_refresh_inline();}')
    replace('void psp_mem_profile_accesses(int enabled){g_access_profile=enabled;}',
            'void psp_mem_profile_accesses(int enabled){g_access_profile=enabled;sho_mem_refresh_inline();}')
    # init: both exits; free; module mapping: both exits.
    replace('''    if (++g_write_serial == 0) g_write_serial++;
    return 0;
}

void psp_mem_free(void) {''', '''    if (++g_write_serial == 0) g_write_serial++;
    sho_mem_refresh_inline();
    return 0;
}

void psp_mem_free(void) {''')
    replace('''    g_module_base = g_module_size = 0;
    g_module_in_ram = g_module_in_vram = g_module_in_scratch = 0;
}''', '''    g_module_base = g_module_size = 0;
    g_module_in_ram = g_module_in_vram = g_module_in_scratch = 0;
    sho_mem_refresh_inline();
}''')
    replace('''        g_module_size = 0;
        g_module_in_ram = g_module_in_vram = g_module_in_scratch = 0;
        return -1;''', '''        g_module_size = 0;
        g_module_in_ram = g_module_in_vram = g_module_in_scratch = 0;
        sho_mem_refresh_inline();
        return -1;''')
    replace('''    g_module_in_scratch = module_overlaps(PSP_SCRATCH_BASE, PSP_SCRATCH_SIZE);
    if (++g_write_serial == 0) g_write_serial++;
    return 0;''', '''    g_module_in_scratch = module_overlaps(PSP_SCRATCH_BASE, PSP_SCRATCH_SIZE);
    if (++g_write_serial == 0) g_write_serial++;
    sho_mem_refresh_inline();
    return 0;''')

    # 00.37: a short RAM fast path at the top of the runtime accessors
    # themselves. The generated code keeps calling them (no code growth, unlike
    # the 00.35b inline copies); a call now costs about a dozen instructions
    # instead of the profile_ptr / mem_ptr_body / note_write_val / mark_write
    # chain. Same flags and the same write-generation stamping as mem_inline.h.
    replace('''#define READ_BODY(TYPE)                              \\
    void *p = profile_ptr(addr, (uint32_t)sizeof(TYPE),1); \\''',
            '''#define READ_BODY(TYPE)                              \\
    if (__builtin_expect(sho_mem_read_ok, 1)) { \\
      const uint32_t a_ = addr & PSP_ADDR_MASK, mo_ = a_ - g_module_base; \\
      if (mo_ < g_module_size) { \\
          if (mo_ <= g_module_size - sizeof(TYPE)) { TYPE v_; memcpy(&v_, g_module + mo_, sizeof v_); return v_; } \\
      } else if (!(g_module_size && a_ < g_module_base && a_ + sizeof(TYPE) > g_module_base)) { \\
          const uint32_t off_ = a_ - PSP_RAM_BASE; \\
          if (off_ <= PSP_RAM_SIZE - sizeof(TYPE)) { TYPE v_; memcpy(&v_, psp_mem.ram + off_, sizeof v_); return v_; } \\
      } } \\
    sho_mem_slow_reads++; \\
    void *p = profile_ptr(addr, (uint32_t)sizeof(TYPE),1); \\''')
    replace('''#define WRITE_BODY(TYPE)                             \\
    void *p = profile_ptr(addr, (uint32_t)sizeof(TYPE),2); \\''',
            '''#define WRITE_BODY(TYPE)                             \\
    if (__builtin_expect(sho_mem_write_ok, 1)) { \\
      const uint32_t a_ = addr & PSP_ADDR_MASK, mo_ = a_ - g_module_base; \\
      uint8_t *base_ = NULL; uint64_t *table_ = NULL; uint32_t off_ = 0; \\
      if (mo_ < g_module_size) { \\
          if (mo_ <= g_module_size - sizeof(TYPE) && g_module_write) { base_ = g_module; table_ = g_module_write; off_ = mo_; } \\
      } else if (!(g_module_size && a_ < g_module_base && a_ + sizeof(TYPE) > g_module_base)) { \\
          off_ = a_ - PSP_RAM_BASE; \\
          if (off_ <= PSP_RAM_SIZE - sizeof(TYPE)) { base_ = psp_mem.ram; table_ = g_ram_write; } \\
      } \\
      if (base_) { \\
          memcpy(base_ + off_, &val, sizeof(TYPE)); \\
          const uint64_t stamp_ = g_write_serial; g_write_pending = 1u; \\
          table_[off_ >> WRITE_GRANULE_SHIFT] = stamp_; \\
          table_[(off_ + (uint32_t)sizeof(TYPE) - 1u) >> WRITE_GRANULE_SHIFT] = stamp_; \\
          return; } } \\
    sho_mem_slow_writes++; \\
    void *p = profile_ptr(addr, (uint32_t)sizeof(TYPE),2); \\''')
    source += '''

/* 00.35: when an inline RAM access equals the runtime function. */
static void sho_mem_refresh_inline(void) {
    /* The module mapping is handled by the fast paths themselves (00.39):
     * inside it, its own buffer and table; touching its start from below,
     * the runtime path. */
    const int ram = psp_mem.ram != NULL;
    sho_mem_read_ok = ram;
    sho_mem_write_ok = ram && !g_access_profile && !g_access_barrier_enabled &&
                       !g_write_observer && !(g_wwatch && g_warmed);
}
'''
    return source
