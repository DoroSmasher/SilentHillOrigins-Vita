#ifndef SHO_WRITE_GRANULE_H
#define SHO_WRITE_GRANULE_H
/* Fable AB2 (2026-11-01): the write-generation granule of guest RAM/VRAM, in
 * bytes = 1 << SHO_WRITE_GRANULE_SHIFT. 8 (256 B) was the historical value; the
 * table then spans 768 KB for 24 MB of RAM and every guest store misses the
 * cache on it (bench206: ~57 of the 90 ns of a store). 12 (4 KB) keeps the
 * table at 48 KB. Consumers compare bytes/hashes when a generation changed
 * (P26, P39, P40), so a coarser granule costs re-checks, not correctness. */
/* Fable M2 (2026-11-01): stamps are epochs. g_write_serial is the epoch every
 * store stamps (no increment per store); g_write_pending records that a store
 * happened. psp_mem_write_serial / psp_mem_range_generation advance the epoch
 * once when something was written since the previous snapshot and answer with
 * the epoch of the writes seen so far: anything stored later is newer. */
#include <stdint.h>
extern uint64_t g_write_serial;
extern uint32_t g_write_pending;
#ifndef SHO_WRITE_GRANULE_SHIFT
#define SHO_WRITE_GRANULE_SHIFT 8
#endif
#endif
