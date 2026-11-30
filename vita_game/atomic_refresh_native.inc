/* Fable A3: native 0896C14C (prepare_atomic_refresh.py, gate
 * SHO_ATOMIC_REFRESH_NATIVE, default on).
 *
 * 0896C14C is T[6] of the standard atomic AllInOne node (private data +24,
 * RW_NATIVE_RECON.md), called by the atomic render callback 0896E108 before
 * the lighting with (atomic, resource entry, mesh header):
 *   - the geometry was locked since its last instance (geometry+0x0C &
 *     0xFFE): the pipeline's reinstance callback, private data +0x10 of node
 *     0 (0896E984 for the standard pipelines), with (atomic, entry+0x18, 1);
 *     the pipeline is atomic+0x6C or the engine default
 *     [[08CF8634] + [08D8D468] + 0x3C]; 0898D3B0(pipeline, 0) is node 0:
 *     pipeline+8 when the pipeline has a node (pipeline+4 > 0);
 *   - more than one morph target (geometry+0x18, signed): 0896C234
 *     interpolates the instanced vertices (entry, header, geometry,
 *     atomic+0x4C).
 * v0 = 1. Both callees stay guest calls (the callback through whatever the
 * private data holds). Only reads before the first call can fail; an
 * unmapped or misaligned object returns 0 and the original runs instead.
 * The callee-saved registers and sp are not touched; ra is the caller's. */
#include <stdint.h>
#include <string.h>
#include <psprecomp/mem.h>
extern volatile uint32_t sho_prof_fn;
/* SHO_AR_WROTE(entry): called right after a call that wrote the entry's data (the reinstance
 * callback, the morph interpolation); the VRW build defines it (prepare_atomic_refresh.py) */
#ifndef SHO_AR_WROTE
#define SHO_AR_WROTE(entry) ((void)0)
#endif
void psp_func_0896C234(void);
static inline int ar_word(uint32_t a, uint32_t *v) {
 const void *p = (a & 3u) ? NULL : psp_mem_read_ptr(a, 4);
 if (!p) return 0;
 memcpy(v, p, 4);
 return 1;
}
int sho_ar_0896C14C(void) {
 const uint32_t atomic = r_a0, entry = r_a1, header = r_a2, ra = r_ra;
 const uint8_t *a = (atomic & 3u) ? NULL : (const uint8_t *)psp_mem_read_ptr(atomic, 0x70u);
 if (!a) return 0;
 uint32_t geometry;
 memcpy(&geometry, a + 0x18, 4);
 const uint8_t *g = (geometry & 3u) ? NULL : (const uint8_t *)psp_mem_read_ptr(geometry, 0x1Cu);
 if (!g) return 0;
 uint16_t locked;
 memcpy(&locked, g + 0x0C, 2);
 uint32_t callback = 0;
 if (locked & 0xFFEu) {
  uint32_t pipeline, nodes, count, data;
  memcpy(&pipeline, a + 0x6C, 4);
  if (!pipeline) {
   uint32_t rw, offset;
   if (!ar_word(0x08CF8634u, &rw) || !ar_word(0x08D8D468u, &offset) || !ar_word(rw + offset + 0x3Cu, &pipeline)) return 0;
  }
  /* no pipeline or no node: the original reads low memory; leave it that */
  if (!pipeline || !ar_word(pipeline + 4u, &count) || !count || !ar_word(pipeline + 8u, &nodes)) return 0;
  if (!ar_word(nodes + 0x14u, &data) || !ar_word(data + 0x10u, &callback)) return 0;
 }
 sho_prof_fn = 0x0896C14Cu;
#ifdef SHO_PROBE
 SHO_PROBE(0x0896C14Cu);
#endif
 if (callback) {   /* reinstance */
  r_a0 = atomic; r_a1 = entry + 0x18u; r_a2 = 1; r_a3 = callback;
  r_ra = 0x0896C1E4u; psp_cpu.pc = 0x0896C1E0u;
  psp_dispatch(callback);
  sho_prof_fn = 0x0896C14Cu;
  SHO_AR_WROTE(entry);
 }
 int32_t targets;
 memcpy(&targets, g + 0x18, 4);
 if (targets > 1) {   /* morph target interpolation */
  r_a0 = entry; r_a1 = header; r_a2 = geometry; r_a3 = atomic + 0x4Cu;
  r_ra = 0x0896C208u; psp_cpu.pc = 0x0896C204u;
  psp_func_0896C234();
  sho_prof_fn = 0x0896C14Cu;
  SHO_AR_WROTE(entry);
 }
 r_ra = ra;
 r_v0 = 1;
 return 1;
}
