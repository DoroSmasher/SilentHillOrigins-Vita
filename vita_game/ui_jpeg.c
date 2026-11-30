/* bug8 (B8, inventory opens slowly): host side of rw_raster_native.inc.
 *
 * Every time a UI screen with a JPEG background (the inventory's bgtexture)
 * becomes active, 088BCE64 -> 088B7BB4 decodes the picture again from the
 * in-memory GlobalStream: 08915D68 (the game's libjpeg 6b: jpeg_read_header,
 * start_decompress, read_scanlines into a 32-bit RwImage, alpha 0xFF), then
 * RwRasterSetFromImage (08988544) and the unlock swizzle (0898A000). On the
 * device (run-lc3d prof.log) that is ~320 sampler hits of libjpeg
 * (089357C0 islow IDCT, 0893296C ycc->rgb, 08933DB8 decode_mcu, 089339E8
 * fill_bit_buffer) + ~77 of 08988544 + ~117 of 0898A000 per open, i.e. the
 * two guest frames of ~440 + ~290 ms before iMsgSetPausedMode.
 *
 * This file decodes the JPEG bytes with stb_image (the same decoder, NEON,
 * that shows the menu movie: MOVIE JPEG VERIFY mismatched_bytes=0 against the
 * scalar build). libjpeg 6b islow and stb differ by rounding only (tests/
 * ui_jpeg_compare.py). Counters and the clock are shared by every batch part
 * that pastes rw_raster_native.inc. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#define STBI_NEON
#else
#include <time.h>
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "third_party/stb_image.h"

/* calls / microseconds: [0] swizzle native, [1] swizzle original, [2] convert native,
 * [3] convert original, [4] jpeg native, [5] jpeg original */
unsigned long long sho_uir_calls[6], sho_uir_us[6];

uint64_t sho_uir_now_us(void) {
#ifdef __vita__
 return (uint64_t)sceKernelGetProcessTimeWide();
#else
 struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
 return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
#endif
}

void sho_uir_report(const char *why) {
 fprintf(stderr, "PERF UI_RASTER why=%s swizzle=%llu/%.1fms swizzle_original=%llu/%.1fms convert=%llu/%.1fms convert_original=%llu/%.1fms jpeg=%llu/%.1fms jpeg_original=%llu/%.1fms\n",
  why, sho_uir_calls[0], sho_uir_us[0] / 1000.0, sho_uir_calls[1], sho_uir_us[1] / 1000.0,
  sho_uir_calls[2], sho_uir_us[2] / 1000.0, sho_uir_calls[3], sho_uir_us[3] / 1000.0,
  sho_uir_calls[4], sho_uir_us[4] / 1000.0, sho_uir_calls[5], sho_uir_us[5] / 1000.0);
}

/* The frame header's sampling: 1 for 3 components with Y 2x2 or 1x1 and
 * Cb, Cr 1x1 (4:2:0, 4:4:4), the layouts where stb and libjpeg 6b agree to a
 * few levels (tests/ui_jpeg_compare.py: 4:2:2 differs by up to 15 at chroma
 * edges, so it and anything else stays with the game's decoder). */
static int ui_jpeg_sampling_ok(const unsigned char *d, unsigned n) {
 if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return 0;
 unsigned i = 2;
 while (i + 4 <= n) {
  if (d[i] != 0xFF) return 0;
  const unsigned m = d[i + 1];
  if (m == 0xFF) { i++; continue; }
  if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) { i += 2; continue; }
  const unsigned len = (unsigned)d[i + 2] << 8 | d[i + 3];
  if (len < 2 || i + 2 + len > n) return 0;
  if (m == 0xC0 || m == 0xC1 || m == 0xC2) {
   const unsigned char *s = d + i + 4;
   if (len < 8 + 9 || s[0] != 8 || s[5] != 3) return 0;
   const unsigned y = s[7], cb = s[10], cr = s[13];
   return (y == 0x22 || y == 0x11) && cb == 0x11 && cr == 0x11;
  }
  if (m == 0xDA || m == 0xD9 || (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)) return 0;
  i += 2 + len;
 }
 return 0;
}

/* Size and component count of a JPEG; 0 when stb cannot read the header or
 * the sampling is not one ui_jpeg_sampling_ok accepts. */
int sho_ui_jpeg_info(const unsigned char *data, unsigned bytes, int *w, int *h, int *comp) {
 if (!ui_jpeg_sampling_ok(data, bytes)) return 0;
 return stbi_info_from_memory(data, (int)bytes, w, h, comp);
}

/* RGBA, 4 bytes a pixel, alpha 255; free with sho_ui_jpeg_free. NULL on failure. */
unsigned char *sho_ui_jpeg_decode(const unsigned char *data, unsigned bytes, int *w, int *h) {
 int c = 0;
 return stbi_load_from_memory(data, (int)bytes, w, h, &c, 4);
}

void sho_ui_jpeg_free(unsigned char *p) { stbi_image_free(p); }

/* The Vita RenderWare driver's JPEG decoder (vrw_platform.h): any JPEG stb reads, no
 * restriction to the layouts where stb matches the game's old decoder. */
int vrwp_jpeg_size(const uint8_t *file, uint32_t bytes, int *w, int *h) {
 int c = 0;
 return file && bytes && bytes <= 0x7FFFFFFFu && stbi_info_from_memory(file, (int)bytes, w, h, &c);
}
uint8_t *vrwp_jpeg_decode(const uint8_t *file, uint32_t bytes, int *w, int *h) {
 int c = 0;
 if (!file || !bytes || bytes > 0x7FFFFFFFu) return NULL;
 return stbi_load_from_memory(file, (int)bytes, w, h, &c, 4);
}
void vrwp_jpeg_free(uint8_t *pixels) { stbi_image_free(pixels); }

/* vrw236 (boot screen): the game's own loading picture (splash272.jpg in SH.ARC of the player's disc image
 * app0:/game.iso; A2.0 archive: 20-byte header {count, header bytes, names offset, names bytes}, 16 bytes an entry
 * {name offset, offset, stored, raw}, zlib when raw != 0) for the host's loading_status (build.py patches it in): read and
 * decoded once, then drawn into the 960 x 544 boot frame (pitch 1024) at every boot message. 1 = drawn, 0 = not (the old
 * black frame then). Nothing of the game ships with the port: the bytes come from the player's image. */
#define Z_PREFIX   /* the build's zlib 1.2.3 is compiled with Z_PREFIX (build.py native-zlib_*) */
#define NO_GZIP
#include "third_party/zlib123/zlib.h"
#include <strings.h>
static int bs_state; static unsigned char *bs_rgba; static int bs_w, bs_h;
static int bs_read(FILE *f, uint64_t off, void *dst, size_t n){ return !fseek(f, (long)off, SEEK_SET) && fread(dst, 1, n, f) == n; }
static uint32_t bs_u32(const uint8_t *p){ uint32_t v; memcpy(&v, p, 4); return v; }
static int bs_iso_find(FILE *f, const char *path, uint32_t *lba, uint32_t *size){
 uint8_t pvd[2048];
 if (!bs_read(f, 16u * 2048u, pvd, sizeof pvd) || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5)) return 0;
 uint32_t dl = bs_u32(pvd + 156 + 2), ds = bs_u32(pvd + 156 + 10);
 static uint8_t sec[2048];
 while (*path == '/') path++;
 while (*path) {
  const char *e = strchr(path, '/'); const size_t len = e ? (size_t)(e - path) : strlen(path);
  int found = 0;
  for (uint32_t o = 0; o < ds && !found; o += 2048u) {
   if (!bs_read(f, (uint64_t)(dl + o / 2048u) * 2048u, sec, sizeof sec)) return 0;
   for (uint32_t q = 0; q < 2048u && sec[q] && !found;) {
    const uint8_t rl = sec[q], nl = sec[q + 32]; const char *nm = (const char *)sec + q + 33;
    size_t cl = nl; for (size_t k = 0; k < nl; k++) if (nm[k] == ';') { cl = k; break; }
    if (cl == len && !strncasecmp(nm, path, len)) { dl = bs_u32(sec + q + 2); ds = bs_u32(sec + q + 10); found = 1; }
    q += rl;
   }
  }
  if (!found) return 0;
  path += len; while (*path == '/') path++;
 }
 *lba = dl; *size = ds; return 1;
}
static int bs_load(void){
 const unsigned long long t0 = sceKernelGetProcessTimeWide();
 extern const char *sho_game_iso(void);   /* host.c */
 FILE *f = sho_game_iso()[0] ? fopen(sho_game_iso(), "rb") : NULL;
 uint32_t lba = 0, size = 0; int why = 1;
 uint8_t *jpg = NULL; uint32_t jn = 0;
 if (f && bs_iso_find(f, "/PSP_GAME/USRDIR/SH.ARC", &lba, &size)) {
  const uint64_t base = (uint64_t)lba * 2048u; uint8_t h[20]; why = 2;
  if (bs_read(f, base, h, 20) && !memcmp(h, "A2.0", 4)) {
   const uint32_t count = bs_u32(h + 4), npos = bs_u32(h + 12), nsize = bs_u32(h + 16); why = 3;
   uint8_t *tab = count && count < 100000u ? malloc(16u * count) : NULL; char *names = nsize && nsize < (4u << 20) ? malloc(nsize + 1u) : NULL;
   if (tab && names && bs_read(f, base + 20u, tab, 16u * count) && bs_read(f, base + npos, names, nsize)) {
    names[nsize] = 0; why = 4;
    for (uint32_t i = 0; i < count; i++) {
     const uint32_t no = bs_u32(tab + 16u * i);
     if (no >= nsize || strcasecmp(names + no, "splash272.jpg")) continue;
     const uint32_t off = bs_u32(tab + 16u * i + 4), stored = bs_u32(tab + 16u * i + 8), raw = bs_u32(tab + 16u * i + 12);
     uint8_t *z = stored && stored < (4u << 20) ? malloc(stored) : NULL; why = 5;
     if (z && bs_read(f, base + off, z, stored)) {
      if (!raw) { jpg = z; jn = stored; z = NULL; }
      else if (raw < (4u << 20) && (jpg = malloc(raw)) != NULL) {
       z_stream zs; memset(&zs, 0, sizeof zs);   /* inflate (uncompr.c is not built) */
       zs.next_in = z; zs.avail_in = stored; zs.next_out = jpg; zs.avail_out = raw;
       const int ok = inflateInit(&zs) == Z_OK && inflate(&zs, Z_FINISH) == Z_STREAM_END && zs.total_out == raw;
       inflateEnd(&zs);
       if (ok) jn = raw; else { free(jpg); jpg = NULL; why = 6; }
      }
     }
     free(z);
     break;
    }
   }
   free(tab); free(names);
  }
 }
 if (f) fclose(f);
 if (jpg) { bs_rgba = sho_ui_jpeg_decode(jpg, jn, &bs_w, &bs_h); why = bs_rgba ? 0 : 7; free(jpg); }
 fprintf(stderr, "BOOT splash %s w=%d h=%d bytes=%u reason=%d ms=%.1f\n", bs_rgba ? "ready" : "missing", bs_w, bs_h, (unsigned)jn, why,
         (double)(sceKernelGetProcessTimeWide() - t0) / 1000.0);
 return bs_rgba && bs_w > 0 && bs_h > 0;
}
int sho_boot_splash(uint32_t *display_mem){
 if (!display_mem) return 0;
 if (!bs_state) bs_state = bs_load() ? 1 : -1;
 if (bs_state < 0) return 0;
 for (int y = 0; y < 544; y++) {   /* scaled to the screen, nearest (the picture is 480 x 272: 2 x 2 a texel) */
  const int sy = y * bs_h / 544; const uint32_t *src = (const uint32_t *)(const void *)(bs_rgba + (size_t)sy * (size_t)bs_w * 4u);
  uint32_t *dst = display_mem + (size_t)y * 1024u;
  for (int x = 0; x < 960; x++) dst[x] = src[x * bs_w / 960];
 }
 return 1;
}
