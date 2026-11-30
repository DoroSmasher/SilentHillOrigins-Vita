/* bug8 (B8, the inventory opens slowly): native RenderWare raster upload
 * steps and the UI JPEG decode (prepare_rw_raster_native.py pastes this into
 * batch-026 (08915D68) and batch-033 (08988544, 0898A000); ui_jpeg.c holds
 * the decoder, the clock and the shared counters).
 *
 * Opening the inventory activates its screen, whose JPEG bgtexture is loaded
 * again each time: 088BCE64 -> 088B7BB4 opens a memory RwStream on the file
 * in GlobalStream, 08915D68 decodes it to a 32-bit RwImage, RwRasterCreate
 * (w, h, 32, 0x504), lock, RwRasterSetFromImage -> 08985E0C -> 08988544,
 * unlock -> 08985BD0 -> 0898A000 (swizzle), image destroyed. run-lc3d (the
 * lc3d device run) prof.log, three opens: per open ~320 sampler hits in the
 * game's libjpeg, ~77 in 08988544 and 117 in 0898A000 (~1.3 ms a hit), the
 * two guest frames of ~440 + ~290 ms before iMsgSetPausedMode in boot.log.
 *
 * 0898A000(bw a0 & 0xFFFF, h a1 & 0xFFFF, pixels a2): rows = min(8, h),
 *   strips = (h + 3) >> 3, chunk = bw * rows; temporary = scratchpad
 *   0x00010000, or RwMalloc(chunk, 0x30411) (table 08CF8634 +0x108, freed
 *   by +0x10C) when chunk > 0x4000. Each strip: memcpy(temp, p, chunk), then
 *   for each 16-byte column c < bw >> 4, for each row r < rows, 16 bytes
 *   temp + c*16 + r*bw -> p, p += 16. Ported exactly, on the same bytes in
 *   the same order (temporary contents included); the guest RwMalloc/RwFree
 *   pair is still called, so the heap sees the same calls.
 * 08988544(raster a0, image a1), v0 = 1: only the case the UI picture uses
 *   is native: same size, image depth 32, raster format nibble 5 (8888):
 *   each row's width*4 bytes copied unchanged (the original copies them a
 *   byte at a time). Everything else runs the original.
 * 08915D68(stream a0), v0 = RwImage: a memory stream (type 3, read) of a
 *   3-component JPEG is decoded by stb_image; the RwImage comes from the
 *   game's own RwImageCreate(w, h, 32) 089773DC + AllocatePixels 089774F4 and
 *   gets R, G, B, 0xFF per pixel, as the original's libjpeg (RGB_PIXELSIZE 4)
 *   + alpha loop writes them; the stream position is left at its end. stb
 *   and libjpeg 6b islow differ by rounding (tests/ui_jpeg_compare.py). Any
 *   other stream, a grey/CMYK JPEG or a failure runs the original. */
#ifndef SHO_RW_RASTER_NATIVE_INC
#define SHO_RW_RASTER_NATIVE_INC 1
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
extern unsigned long long sho_uir_calls[6], sho_uir_us[6];
extern volatile uint32_t sho_prof_fn;
uint64_t sho_uir_now_us(void);
void sho_uir_report(const char *why);
int sho_ui_jpeg_info(const unsigned char *data, unsigned bytes, int *w, int *h, int *comp);
unsigned char *sho_ui_jpeg_decode(const unsigned char *data, unsigned bytes, int *w, int *h);
void sho_ui_jpeg_free(unsigned char *p);
uint32_t psp_call_guest(uint32_t addr, const uint32_t *args, int nargs);

static inline uint32_t uir_w32(uint32_t a, int *ok) {
 const uint8_t *p = psp_mem_read_ptr(a, 4);
 if (!p) { *ok = 0; return 0; }
 uint32_t v; memcpy(&v, p, 4); return v;
}
static inline void uir_count(unsigned k, uint64_t t0) {
 sho_uir_calls[k]++; sho_uir_us[k] += sho_uir_now_us() - t0;
 if (k < 4 && !(sho_uir_calls[k] & 4095u)) sho_uir_report("count");
}

/* The original's strip loop on host bytes: p = the first byte it touches. */
static void uir_swizzle_core(uint8_t *p, uint32_t bw, uint32_t rows, uint32_t strips, uint8_t *tmp) {
 const uint32_t cols = bw >> 4, chunk = bw * rows;
 for (uint32_t s = 0; s < strips; s++) {
  memcpy(tmp, p, chunk);
  for (uint32_t c = 0; c < cols; c++) {
   const uint8_t *src = tmp + c * 16u;
   for (uint32_t r = 0; r < rows; r++, src += bw, p += 16) memcpy(p, src, 16);
  }
 }
}

static int uir_swizzle(void) {
 const uint32_t bw = r_a0 & 0xFFFFu, h = r_a1 & 0xFFFFu, p = r_a2;
 const uint32_t rows = h < 8u ? h : 8u, strips = (h + 3u) >> 3, chunk = bw * rows, cols = bw >> 4;
 if (!strips || !cols || !rows) return 0;          /* nothing to move: the original is cheap */
 const uint32_t adv = cols * rows * 16u, span = (strips - 1u) * adv + chunk;
 if (span > (32u << 20)) return 0;
 int ok = 1;
 uint32_t table = 0, heap = 0;
 if (chunk > 0x4000u) {
  table = uir_w32(0x08CF8634u, &ok);
  const uint32_t fn = uir_w32(table + 0x108u, &ok);
  if (!ok || !fn) return 0;
  const uint32_t args[2] = {chunk, 0x30411u};
  heap = psp_call_guest(fn, args, 2);
  if (!heap) return 0;                             /* the original would use address 0: let it */
 }
 static uint8_t small[0x10000];
 uint8_t *tmp = chunk <= sizeof small ? small : malloc(chunk);
 uint8_t *hp = tmp ? psp_mem_ptr(p, span) : NULL;
 if (!hp) {
  if (tmp && tmp != small) free(tmp);
  if (heap) { const uint32_t fn = uir_w32(table + 0x10Cu, &ok); const uint32_t a[1] = {heap}; if (fn) psp_call_guest(fn, a, 1); }
  return 0;
 }
 uir_swizzle_core(hp, bw, rows, strips, tmp);
 psp_mem_mark_write(p, span);
 /* the temporary ends holding the last strip, as the original's does */
 (void)psp_mem_write_block(heap ? heap : 0x00010000u, tmp, chunk);
 if (tmp != small) free(tmp);
 if (heap) {
  const uint32_t fn = uir_w32(table + 0x10Cu, &ok);
  const uint32_t a[1] = {heap};
  if (fn) psp_call_guest(fn, a, 1);
 }
 return 1;
}

static int uir_convert(void) {
 const uint32_t ras = r_a0, img = r_a1;
 int ok = 1;
 const uint32_t iw = uir_w32(img + 4u, &ok), ih = uir_w32(img + 8u, &ok), depth = uir_w32(img + 0xCu, &ok);
 const uint32_t istride = uir_w32(img + 0x10u, &ok), ipix = uir_w32(img + 0x14u, &ok);
 const uint32_t rw = uir_w32(ras + 0xCu, &ok), rh = uir_w32(ras + 0x10u, &ok);
 const uint32_t rstride = uir_w32(ras + 0x18u, &ok), rpix = uir_w32(ras + 4u, &ok);
 const uint8_t *format = psp_mem_read_ptr(ras + 0x23u, 1);
 if (!ok || !format || iw != rw || ih != rh || depth != 32u || (*format & 0xFu) != 5u) return 0;
 if ((int32_t)iw <= 0 || (int32_t)ih <= 0 || iw > 4096u || ih > 4096u) return 0;
 const uint32_t row = iw * 4u;
 for (uint32_t y = 0; y < ih; y++) {
  const uint8_t *s = psp_mem_read_ptr(ipix + y * istride, row);
  uint8_t *d = psp_mem_ptr(rpix + y * rstride, row);
  if (!s || !d) return 0;                          /* the original redoes every row from the same image */
  memmove(d, s, row);
  psp_mem_mark_write(rpix + y * rstride, row);
 }
 r_v0 = 1;
 return 1;
}

/* The RwImage of a whole JPEG file in host bytes, or 0 (nothing allocated). */
static uint32_t uir_jpeg_image(const uint8_t *src, uint32_t n, int *native_w, int *native_h) {
 int ok = 1;
 int w = 0, h = 0, c = 0;
 if (!src || !sho_ui_jpeg_info(src, n, &w, &h, &c) || c != 3 || w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0;
 int dw = 0, dh = 0;
 unsigned char *rgba = sho_ui_jpeg_decode(src, n, &dw, &dh);
 if (!rgba) return 0;
 if (dw != w || dh != h) { sho_ui_jpeg_free(rgba); return 0; }
 const uint32_t args[3] = {(uint32_t)w, (uint32_t)h, 32u};
 const uint32_t img = psp_call_guest(0x089773DCu, args, 3);
 if (!img) { sho_ui_jpeg_free(rgba); return 0; }
 const uint32_t one[1] = {img};
 if (!psp_call_guest(0x089774F4u, one, 1)) { psp_call_guest(0x08977484u, one, 1); sho_ui_jpeg_free(rgba); return 0; }
 const uint32_t stride = uir_w32(img + 0x10u, &ok), pix = uir_w32(img + 0x14u, &ok);
 const uint32_t row = (uint32_t)w * 4u;
 for (int y = 0; ok && y < h; y++) {
  uint8_t *d = psp_mem_ptr(pix + (uint32_t)y * stride, row);
  if (!d) { ok = 0; break; }
  memcpy(d, rgba + (size_t)y * row, row);
  psp_mem_mark_write(pix + (uint32_t)y * stride, row);
 }
 sho_ui_jpeg_free(rgba);
 if (!ok || stride < row) { psp_call_guest(0x08977484u, one, 1); return 0; }
 *native_w = w; *native_h = h;
 return img;
}

/* A memory stream (type 3, read; 088B7BB4's inventory picture). */
static int uir_jpeg(int *native_w, int *native_h, uint32_t *bytes) {
 const uint32_t st = r_a0;
 int ok = 1;
 if (!st) return 0;
 const uint32_t type = uir_w32(st, &ok), access = uir_w32(st + 4u, &ok);
 const uint32_t pos = uir_w32(st + 0xCu, &ok), size = uir_w32(st + 0x10u, &ok), mem = uir_w32(st + 0x14u, &ok);
 if (!ok || type != 3u || access != 1u || !mem || pos >= size || size - pos > (16u << 20)) return 0;
 const uint32_t n = size - pos;
 const uint32_t img = uir_jpeg_image(psp_mem_read_ptr(mem + pos, n), n, native_w, native_h);
 if (!img) return 0;
 (void)psp_mem_write_block(st + 0xCu, &size, 4);  /* the decoder has read the stream to its end */
 *bytes = n;
 r_v0 = img;
 return 1;
}

/* tips: a file (type 1/2) or callback (type 4) read stream. The Tips pages
 * (tip_NN.jpg via 088DC800 / 088B7C8C -> 089141BC), the splash (088DB864)
 * and the accessory pictures are zlib entries of SH.ARC, so 089141BC hands
 * 08915D68 a type-4 stream whose read callback inflates (08914FFC); the
 * memory-stream path above declined them (run-merge2d: UI_JPEG native=0 for
 * every TIP_NN, ~215 ms each, INFLATE STREAM out=35181 = tip_01.jpg). The
 * original's source manager (08920EEC) pulls the stream through RwStreamRead
 * 08994A18 in 0x1000-byte pieces into a buffer from 08910A48; this reads it
 * the same way to its end (a short read), then decodes the bytes. Such a
 * stream cannot be rewound, so when stb declines the bytes the original
 * runs on a type-3 memory stream over them (08994E4C(3, 1, {data, size}),
 * as 088B7BB4 builds one), closed by 08994D2C afterwards. Every picture is
 * 4:4:4 or 4:2:0 and within 3 levels of libjpeg islow (tests/
 * tips_jpeg_compare.py on the US SH.ARC: tip/acc/splash272, 43 files). */
static int uir_jpeg_stream(void (*original)(void), int *native_w, int *native_h, uint32_t *bytes) {
 const uint32_t st = r_a0;
 int ok = 1;
 if (!st) return -1;
 const uint32_t type = uir_w32(st, &ok), access = uir_w32(st + 4u, &ok);
 if (!ok || access != 1u || !(type == 1u || type == 2u || type == 4u)) return -1;
 const uint32_t piece = 0x1000u;
 uint32_t a[3] = {piece, 2u, 0u};
 const uint32_t buf = psp_call_guest(0x08910A48u, a, 2);
 if (!buf) return -1;
 uint8_t *data = NULL; uint32_t n = 0, cap = 0;
 for (;;) {
  a[0] = st; a[1] = buf; a[2] = piece;
  const uint32_t got = psp_call_guest(0x08994A18u, a, 3);
  if (!got || got > piece) break;
  if (n + got > (16u << 20)) { ok = 0; break; }
  if (n + got > cap) {
   cap = cap ? cap * 2u : 0x10000u;
   while (cap < n + got) cap *= 2u;
   uint8_t *grown = realloc(data, cap);
   if (!grown) { ok = 0; break; }
   data = grown;
  }
  const uint8_t *p = psp_mem_read_ptr(buf, got);
  if (!p) { ok = 0; break; }
  memcpy(data + n, p, got); n += got;
  if (got < piece) break;
 }
 a[0] = buf;
 psp_call_guest(0x089109DCu, a, 1);
 *bytes = n;
 const uint32_t img = ok && n ? uir_jpeg_image(data, n, native_w, native_h) : 0;
 if (img) { free(data); r_v0 = img; return 1; }
 /* the original on a memory stream over the same bytes: {data, size} sits after them */
 uint32_t mem = 0, ms = 0;
 if (data && n) {
  a[0] = n + 8u; a[1] = 2u;
  mem = psp_call_guest(0x08910A48u, a, 2);
 }
 if (mem && psp_mem_write_block(mem, data, n) == 0) {
  const uint32_t pair[2] = {mem, n};
  if (psp_mem_write_block(mem + n, pair, 8) == 0) {
   a[0] = 3u; a[1] = 1u; a[2] = mem + n;
   ms = psp_call_guest(0x08994E4Cu, a, 3);
  }
 }
 free(data);
 const uint32_t saved_a0 = r_a0;
 r_a0 = ms;                           /* ms == 0: what the original does with an empty stream */
 if (ms) original();
 else r_v0 = 0;
 const uint32_t v0 = r_v0;
 r_a0 = saved_a0;
 if (ms) { a[0] = ms; a[1] = 0u; psp_call_guest(0x08994D2Cu, a, 2); }
 if (mem) { a[0] = mem; psp_call_guest(0x089109DCu, a, 1); }
 r_v0 = v0;
 return 0;
}

static void uir_jpeg_wrapper(void (*original)(void)) {
 const uint64_t t0 = sho_uir_now_us();
 int w = 0, h = 0; uint32_t n = 0;
 const uint32_t prof = sho_prof_fn;
 sho_prof_fn = 0x08915D68u;
 int native = uir_jpeg(&w, &h, &n), kind = 3;
 int ran = native;
 if (!native) {
  const int r = uir_jpeg_stream(original, &w, &h, &n);
  if (r >= 0) { kind = 4; native = r; ran = 1; }
 }
 sho_prof_fn = prof;
 if (!ran) { kind = 0; original(); }
 const uint64_t us = sho_uir_now_us() - t0;
 sho_uir_calls[native ? 4 : 5]++; sho_uir_us[native ? 4 : 5] += us;
 fprintf(stderr, "UI_JPEG native=%d stream=%d w=%d h=%d bytes=%u ms=%.2f\n", native, kind, w, h, (unsigned)n, us / 1000.0);
 sho_uir_report("jpeg");
}
#endif
