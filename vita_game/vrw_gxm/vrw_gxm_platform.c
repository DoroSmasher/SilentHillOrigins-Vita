/* The Vita GXM backend: frames and pictures (vrw_backend.h).
 *
 * TEMPORARY GLUE (platform split, step 1): these forward to the old Vita platform layer
 * (vrwp_* of vrw_present.inc and ui_jpeg.c, declared in vrw_gxm_platform.h). Step 2 replaces
 * them with the backend's own present and JPEG decoder. No logic here. */
#include <stdint.h>
#include "vrw_backend.h"
#include "vrw_gxm.h"
#include "vrw_gxm_platform.h"

void vrwb_present(void){ vrwp_present(vrw_gxm_render_frame); }
void vrwb_present_wait(void){ vrwp_present_wait(); }
void vrwb_show_side(void){ vrwp_show_side(); }   /* vrw185 */
void vrwb_publish(void){ vrwp_publish(vrw_gxm_render_frame); }
int vrwb_shown(void){ return vrwp_shown(); }

int vrwb_jpeg_size(const uint8_t *file, uint32_t bytes, int *w, int *h){ return vrwp_jpeg_size(file, bytes, w, h); }
uint8_t *vrwb_jpeg_decode(const uint8_t *file, uint32_t bytes, int *w, int *h){ return vrwp_jpeg_decode(file, bytes, w, h); }
void vrwb_jpeg_free(uint8_t *pixels){ vrwp_jpeg_free(pixels); }
