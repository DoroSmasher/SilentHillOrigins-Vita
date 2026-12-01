/* Claude: RAM-window reads. Appended to mem.c (needs the module
 * statics). The generated code reads its stack through
 * sho_sp_r32/sho_sp_rf (prepare_claude_sp.py): one subtract-and-compare
 * against this window, then a direct load; anything outside goes to the
 * normal psp_read32/psp_read_f32.
 *
 * The window is [end of the module mapping, end of RAM - 4]: guest stacks live
 * in RAM above the game module, never inside it, and RAM reads have no
 * observer or barrier in the runtime fast path (sho_mem_read_ok is only "RAM
 * allocated"). span = 0 disables it (every access takes the old path). */
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
struct sho_spw_t sho_spw = { 1u, 0u, NULL };
uint32_t sho_sp_on = 1;

static void sho_sp_refresh_reads(void) {
    if (!psp_mem.ram || !sho_sp_on) { sho_spw.lo = 1u; sho_spw.span = 0u; return; }
    uint32_t lo = PSP_RAM_BASE;
    if (g_module_size) {
        const uint64_t end = (uint64_t)g_module_base + g_module_size;
        if (end > lo) lo = end > 0xFFFFFFF0ull ? 0xFFFFFFF0u : (uint32_t)end;
    }
    lo = (lo + 15u) & ~15u;
    const uint32_t top = PSP_RAM_BASE + PSP_RAM_SIZE - 4u;
    if (lo >= top) { sho_spw.lo = 1u; sho_spw.span = 0u; return; }
    sho_spw.base = psp_mem.ram;
    sho_spw.lo = lo;
    sho_spw.span = top - lo;
}

/* Claude: RAM-window stores (stack-relative first, see prepare_claude_sp.py).
 * The same window, open only while the runtime write fast path itself would
 * apply (sho_mem_write_ok: RAM allocated, no access profiling, barrier, write
 * observer or armed write watch) and sho_spw_write_on is set. A store inside
 * does exactly what the runtime fast body does for RAM: the bytes, then
 * the current epoch (Fable M2) stamped on the first and last
 * granule. sho_sp_refresh runs at the end of sho_mem_refresh_inline, after
 * the write flag is recomputed. Outside: the normal psp_write32/psp_write_f32. */
struct sho_spw_t sho_spww = { 1u, 0u, NULL };
uint32_t sho_spw_write_on = 0; /* c10 deferred; production codegen uses reads only. */

static void sho_sp_refresh_writes(void) {
    if (sho_spw.span && sho_spw_write_on && sho_mem_write_ok) sho_spww = sho_spw;
    else { sho_spww.lo = 1u; sho_spww.span = 0u; sho_spww.base = NULL; }
}

/* Claude 177: compact memory calls of the lean generated code
 * (prepare_c77.py). sho_w177 / sho_wf177 are the runtime store fast body
 * (WRITE_BODY above) for 4 bytes, without the profiler tag and with the
 * serial incremented through its low word -- same bytes, same serial values,
 * same first/last granule stamps in the same table -- else psp_write32 /
 * psp_write_f32. sho_r177 / sho_rf177 serve the reads the c8 window does not
 * cover: the module buffer (the game's globals) as READ_BODY does, else
 * psp_read32 / psp_read_f32. */
typedef uint32_t __attribute__((may_alias)) sho_u32a177;
static inline __attribute__((always_inline)) uint64_t sho_serial177(void) {
    g_write_pending = 1u;   /* Fable M2: the epoch, no increment per store */
    return g_write_serial;
}
/* 02.02: out-of-line word stores use pre-resolved whole pages. No codegen
 * expansion and no deferred writes. Partial module pages keep the old path.
 * Entries contain both the byte backing and its own generation table: a
 * module store must never stamp the underlying RAM table. */
/* 02.04 isolated control: retain map allocation/refresh, use original compact stores. */
#define SHO_STORE202_ENABLED 0
#define SHO_STORE202_SHIFT 12u
#define SHO_STORE202_SIZE (1u << SHO_STORE202_SHIFT)
struct sho_store202_page { uint8_t *bytes; uint64_t *stamps; };
static struct sho_store202_page sho_store202_pages[PSP_RAM_SIZE / SHO_STORE202_SIZE];
static struct { uint8_t *ram, *module; uint64_t *stamps; uint32_t base, size; } sho_store202_map;
static void sho_store202_refresh(void) {
    if (sho_store202_map.ram == psp_mem.ram && sho_store202_map.module == g_module &&
        sho_store202_map.stamps == g_module_write && sho_store202_map.base == g_module_base &&
        sho_store202_map.size == g_module_size) return;
    sho_store202_map.ram = psp_mem.ram; sho_store202_map.module = g_module;
    sho_store202_map.stamps = g_module_write; sho_store202_map.base = g_module_base;
    sho_store202_map.size = g_module_size;
    const uint64_t end = (uint64_t)g_module_base + g_module_size;
    unsigned routed = 0;
    for (unsigned i = 0; i < PSP_RAM_SIZE / SHO_STORE202_SIZE; i++) {
        const uint32_t a = PSP_RAM_BASE + i * SHO_STORE202_SIZE;
        struct sho_store202_page *p = &sho_store202_pages[i];
        p->bytes = NULL; p->stamps = NULL;
        if (!psp_mem.ram) continue;
        if (g_module_size && a < end && (uint64_t)a + SHO_STORE202_SIZE > g_module_base) {
            if (a >= g_module_base && (uint64_t)a + SHO_STORE202_SIZE <= end &&
                !(g_module_base & 255u) && g_module && g_module_write) {
                const uint32_t off = a - g_module_base;
                p->bytes = g_module + off; p->stamps = g_module_write + (off >> 8);
            }
        } else {
            p->bytes = psp_mem.ram + i * SHO_STORE202_SIZE;
            p->stamps = g_ram_write + ((i * SHO_STORE202_SIZE) >> 8);
        }
        routed += p->bytes != NULL;
    }
    fprintf(stderr, "MEM202 page_router=%u pages=%u table_bytes=%u module=%08X/%u immediate_stamps=1 compact_calls=1\n",
        SHO_STORE202_ENABLED, routed, (unsigned)sizeof sho_store202_pages, g_module_base, g_module_size);
}
static inline __attribute__((always_inline)) int sho_store202(uint32_t addr, const void *val) {
    const uint32_t off = (addr & PSP_ADDR_MASK) - PSP_RAM_BASE;
    const uint32_t local = off & (SHO_STORE202_SIZE - 1u);
    if (!__builtin_expect(sho_mem_write_ok && off <= PSP_RAM_SIZE - 4u &&
                          local <= SHO_STORE202_SIZE - 4u, 1)) return 0;
    const struct sho_store202_page *p = &sho_store202_pages[off >> SHO_STORE202_SHIFT];
    if (!p->bytes) return 0;
    memcpy(p->bytes + local, val, 4);
    const uint64_t s = sho_serial177();
    p->stamps[local >> SHO_WRITE_GRANULE_SHIFT] = s;
    if (__builtin_expect(((local + 3u) ^ local) >> 8, 0)) p->stamps[(local + 3u) >> SHO_WRITE_GRANULE_SHIFT] = s;
    return 1;
}
static inline __attribute__((always_inline)) int sho_w177_body(uint32_t addr, const void *val) {
    if (!__builtin_expect(sho_mem_write_ok, 1)) return 0;
    const uint32_t a_ = addr & PSP_ADDR_MASK, mo_ = a_ - g_module_base;
    uint8_t *base_ = NULL; uint64_t *table_ = NULL; uint32_t off_ = 0;
    if (mo_ < g_module_size) {
        if (mo_ <= g_module_size - 4u && g_module_write) { base_ = g_module; table_ = g_module_write; off_ = mo_; }
    } else if (!(g_module_size && a_ < g_module_base && a_ + 4u > g_module_base)) {
        off_ = a_ - PSP_RAM_BASE;
        if (off_ <= PSP_RAM_SIZE - 4u) { base_ = psp_mem.ram; table_ = g_ram_write; }
    }
    if (!base_) return 0;
    memcpy(base_ + off_, val, 4);
    const uint64_t s = sho_serial177();
    table_[off_ >> WRITE_GRANULE_SHIFT] = s;
    if (__builtin_expect(((off_ + 3u) ^ off_) >> WRITE_GRANULE_SHIFT, 0)) table_[(off_ + 3u) >> WRITE_GRANULE_SHIFT] = s;
    return 1;
}
/* SHO_FIX_GAMEPHYS (game/phys, default 0; this file only). Every guest word store
 * is one call of sho_w177: about 12 stores per 100 guest instructions in the code
 * the town sampler hits (static count, weighted by samples), and the body above
 * ran about 50 instructions on the RAM path, with two taken branches, a push and
 * seven separate loads of mapping globals. That is the largest single share of the
 * recompiled code's instructions, and it costs one object to change: no batch.
 *
 * The same stores, decided in one compare. The mapping is folded into two windows
 * by sho_sp_refresh, which runs after every change of sho_mem_write_ok, psp_mem.ram
 * and g_module* (sho_mem_refresh_inline; a window is closed when the flag is):
 *   RAM    [module end rounded up to a granule, end of RAM - 4], the old path's
 *          "above the module" case. Stacks and the game's heap live here.
 *   module [g_module_base, end - 4], when g_module_write exists.
 * n = 0 closes a window. Any other address, and any state where a window is closed,
 * takes sho_w177_body as before, so low RAM, straddles of the module's edges, VRAM,
 * scratchpad, watches, barriers and observers behave as they did. Inside a window:
 * the same bytes, then sho_serial177 (pending, then the epoch), then the same first
 * and last granule stamps in the same table, in that order. The RAM window starts on
 * a granule, so its offset has the old offset's low bits and the straddle test and
 * the stamp index agree with the old ones (ram_stamps is g_ram_write at that granule).
 * Proof: tests/gamephys_store_test.py (old and new code, same random store sequences
 * at the edges, memory, tables and fallbacks compared).
 *   SHO_FIX_GAMEPHYS_STORE  sho_w177, sho_wf177
 *   SHO_FIX_GAMEPHYS_LOAD   sho_r177, sho_rf177 (the module window, read side)
 * 0: the code below this block runs as before. */
#ifndef SHO_FIX_GAMEPHYS
#define SHO_FIX_GAMEPHYS 1
#endif
#ifndef SHO_FIX_GAMEPHYS_STORE
#define SHO_FIX_GAMEPHYS_STORE SHO_FIX_GAMEPHYS
#endif
#ifndef SHO_FIX_GAMEPHYS_LOAD
#define SHO_FIX_GAMEPHYS_LOAD SHO_FIX_GAMEPHYS
#endif
#if SHO_FIX_GAMEPHYS_STORE
struct sho_w178_t { uint32_t ram_lo, ram_n; uint8_t *ram_bytes; uint64_t *ram_stamps;
                    uint32_t mod_lo, mod_n; uint8_t *mod_bytes; uint64_t *mod_stamps; };
static struct sho_w178_t sho_w178;
static void sho_w178_refresh(void) {
    struct sho_w178_t w;
    memset(&w, 0, sizeof w);
    if (sho_mem_write_ok && psp_mem.ram) {
        const uint64_t end = (uint64_t)g_module_base + g_module_size, top = (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE - 4u;
        uint64_t lo = g_module_size && end > PSP_RAM_BASE ? end : PSP_RAM_BASE;
        lo = (lo + WRITE_GRANULE - 1u) & ~(uint64_t)(WRITE_GRANULE - 1u);
        if (lo <= top) {
            const uint32_t off = (uint32_t)(lo - PSP_RAM_BASE);
            w.ram_lo = (uint32_t)lo; w.ram_n = (uint32_t)(top - lo) + 1u;
            w.ram_bytes = psp_mem.ram + off; w.ram_stamps = g_ram_write + (off >> WRITE_GRANULE_SHIFT);
        }
    }
    if (sho_mem_write_ok && g_module && g_module_write && g_module_size >= 4u) {
        w.mod_lo = g_module_base; w.mod_n = g_module_size - 3u;
        w.mod_bytes = g_module; w.mod_stamps = g_module_write;
    }
    if (!memcmp(&w, &sho_w178, sizeof w)) return;   /* sho_insn_report refreshes every second */
    const uint32_t ram_n = w.ram_n, mod_n = w.mod_n;
    __atomic_store_n(&sho_w178.ram_n, 0u, __ATOMIC_SEQ_CST); __atomic_store_n(&sho_w178.mod_n, 0u, __ATOMIC_SEQ_CST);
    w.ram_n = 0u; w.mod_n = 0u; sho_w178 = w;
    __atomic_store_n(&sho_w178.ram_n, ram_n, __ATOMIC_SEQ_CST); __atomic_store_n(&sho_w178.mod_n, mod_n, __ATOMIC_SEQ_CST);
}
static inline __attribute__((always_inline)) void sho_w178_put(uint8_t *base, uint64_t *table, uint32_t o, const void *val) {
    memcpy(base + o, val, 4);
    __asm__ volatile("" ::: "memory");   /* the order of the old object: bytes, pending, epoch, stamps. A store */
    g_write_pending = 1u;                /* that read the epoch before it raised pending could be stamped older */
    __asm__ volatile("" ::: "memory");   /* than a snapshot taken between the two on another thread. */
    const uint64_t s = g_write_serial;
    table[o >> WRITE_GRANULE_SHIFT] = s;
    if (__builtin_expect((o & (WRITE_GRANULE - 1u)) > WRITE_GRANULE - 4u, 0)) table[(o + 3u) >> WRITE_GRANULE_SHIFT] = s;
}
/* The RAM window stays in the leaf itself (no frame, no saved register); the rest
 * is one tail call: the module window, then the old body. */
static void __attribute__((noinline)) sho_w178_rest(uint32_t a, uint32_t v) {
    const uint32_t o = (a & PSP_ADDR_MASK) - sho_w178.mod_lo;
    if (__builtin_expect(o < sho_w178.mod_n, 1)) { sho_w178_put(sho_w178.mod_bytes, sho_w178.mod_stamps, o, &v); return; }
    if (!sho_w177_body(a, &v)) psp_write32(a, v);
}
static void __attribute__((noinline)) sho_wf178_rest(uint32_t a, float v) {
    const uint32_t o = (a & PSP_ADDR_MASK) - sho_w178.mod_lo;
    if (__builtin_expect(o < sho_w178.mod_n, 1)) { sho_w178_put(sho_w178.mod_bytes, sho_w178.mod_stamps, o, &v); return; }
    if (!sho_w177_body(a, &v)) psp_write_f32(a, v);
}
void sho_w177(uint32_t a, uint32_t v) {
    const uint32_t o = (a & PSP_ADDR_MASK) - sho_w178.ram_lo;
    if (__builtin_expect(o < sho_w178.ram_n, 1)) { sho_w178_put(sho_w178.ram_bytes, sho_w178.ram_stamps, o, &v); return; }
    sho_w178_rest(a, v);
}
void sho_wf177(uint32_t a, float v) {
    const uint32_t o = (a & PSP_ADDR_MASK) - sho_w178.ram_lo;
    if (__builtin_expect(o < sho_w178.ram_n, 1)) { sho_w178_put(sho_w178.ram_bytes, sho_w178.ram_stamps, o, &v); return; }
    sho_wf178_rest(a, v);
}
#else
static void sho_w178_refresh(void) {}
#if SHO_STORE202_ENABLED
static void __attribute__((noinline)) sho_w202_slow(uint32_t a, uint32_t v) {
    if (!sho_w177_body(a, &v)) psp_write32(a, v);
}
static void __attribute__((noinline)) sho_wf202_slow(uint32_t a, float v) {
    if (!sho_w177_body(a, &v)) psp_write_f32(a, v);
}
void sho_w177(uint32_t a, uint32_t v) { if (!sho_store202(a, &v)) sho_w202_slow(a, v); }
void sho_wf177(uint32_t a, float v) { if (!sho_store202(a, &v)) sho_wf202_slow(a, v); }
#else
void sho_w177(uint32_t a, uint32_t v) { if (!sho_w177_body(a, &v)) psp_write32(a, v); }
void sho_wf177(uint32_t a, float v) { if (!sho_w177_body(a, &v)) psp_write_f32(a, v); }
#endif
#endif   /* SHO_FIX_GAMEPHYS_STORE */
#if SHO_FIX_GAMEPHYS_LOAD
/* The reads the RAM window of sho_sp_r32 leaves here are the game's globals: one
 * compare instead of three loads and two compares. Window: as the test below it,
 * mo <= size - 4 with the read flag up; else psp_read32 / psp_read_f32, as before. */
static struct { uint32_t lo, n; const uint8_t *bytes; } sho_r178;
static void sho_r178_refresh(void) {
    const uint32_t n = !sho_mem_read_ok || !g_module ? 0u : g_module_size >= 4u ? g_module_size - 3u : g_module_size;
    if (n == sho_r178.n && g_module_base == sho_r178.lo && g_module == sho_r178.bytes) return;
    __atomic_store_n(&sho_r178.n, 0u, __ATOMIC_SEQ_CST);
    sho_r178.lo = g_module_base; sho_r178.bytes = g_module;
    __atomic_store_n(&sho_r178.n, n, __ATOMIC_SEQ_CST);
}
uint32_t sho_r177(uint32_t a) {
    const uint32_t mo = (a & PSP_ADDR_MASK) - sho_r178.lo;
    if (__builtin_expect(mo < sho_r178.n, 1)) { uint32_t v; memcpy(&v, sho_r178.bytes + mo, 4); return v; }
    return psp_read32(a);
}
float sho_rf177(uint32_t a) {
    const uint32_t mo = (a & PSP_ADDR_MASK) - sho_r178.lo;
    if (__builtin_expect(mo < sho_r178.n, 1)) { float v; memcpy(&v, sho_r178.bytes + mo, 4); return v; }
    return psp_read_f32(a);
}
#else
static void sho_r178_refresh(void) {}
uint32_t sho_r177(uint32_t a) {
    const uint32_t mo = (a & PSP_ADDR_MASK) - g_module_base;
    if (__builtin_expect(sho_mem_read_ok && mo < g_module_size && mo <= g_module_size - 4u, 1)) { uint32_t v; memcpy(&v, g_module + mo, 4); return v; }
    return psp_read32(a);
}
float sho_rf177(uint32_t a) {
    const uint32_t mo = (a & PSP_ADDR_MASK) - g_module_base;
    if (__builtin_expect(sho_mem_read_ok && mo < g_module_size && mo <= g_module_size - 4u, 1)) { float v; memcpy(&v, g_module + mo, 4); return v; }
    return psp_read_f32(a);
}
#endif
void sho_sp_refresh(void) { sho_sp_refresh_reads(); sho_sp_refresh_writes(); sho_store202_refresh(); sho_w178_refresh(); sho_r178_refresh(); }

/* Claude 88c: block forms of the same fast bodies for native code. A block
 * of n <= 256 bytes inside RAM or inside the module buffer (not straddling
 * their boundary): reads copy directly (sho_mem_read_ok); writes copy and
 * stamp one new serial on every write granule the block touches, as
 * sho_w177_body does for 4 bytes and psp_mem_mark_write for a block (one
 * serial per block). Otherwise the generic psp_mem_*_block path. */
static inline const uint8_t *sho_fast_base(uint32_t addr, uint32_t n, uint64_t **table, uint32_t *off) {
    const uint32_t a = addr & PSP_ADDR_MASK, mo = a - g_module_base;
    if (mo < g_module_size) {
        if (n <= g_module_size && mo <= g_module_size - n) { *table = g_module_write; *off = mo; return g_module; }
        return NULL;
    }
    if (g_module_size && a < g_module_base && a + n > g_module_base) return NULL;
    const uint32_t o = a - PSP_RAM_BASE;
    if (o <= PSP_RAM_SIZE - n && psp_mem.ram) { *table = g_ram_write; *off = o; return psp_mem.ram; }
    return NULL;
}
int sho_fast_read_block(void *dst, uint32_t addr, uint32_t n) {
    uint64_t *table; uint32_t off;
    const uint8_t *base = n <= 256u && sho_mem_read_ok ? sho_fast_base(addr, n, &table, &off) : NULL;
    if (!base) return psp_mem_read_block(dst, addr, n);
    memcpy(dst, base + off, n);
    return 0;
}
int sho_fast_write_block(uint32_t addr, const void *src, uint32_t n) {
    uint64_t *table = NULL; uint32_t off;
    uint8_t *base = n && n <= 256u && sho_mem_write_ok ? (uint8_t *)sho_fast_base(addr, n, &table, &off) : NULL;
    if (!base || !table) return psp_mem_write_block(addr, src, n);
    memcpy(base + off, src, n);
    const uint64_t s = sho_serial177();
    for (uint32_t g = off >> WRITE_GRANULE_SHIFT, last = (off + n - 1u) >> WRITE_GRANULE_SHIFT; g <= last; g++) table[g] = s;
    return 0;
}
