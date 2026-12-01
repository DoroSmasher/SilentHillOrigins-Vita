/* Port options, the guest boundary (Camera / Noise filter rows in the New Game, Options and Extra Options
 * screens): six game functions get a native front (build.py renames the
 * generated wrappers to native_reference_*, SHO_PORT_OPTIONS, default on). The setting and the text
 * edits are pure C in native/port_options.c.
 *
 * REA pseudocode (sho-rea-decomp/seeded/functions):
 *   0891448C ReadWholeNamedFile(path a0, size* a1 (may be 0), extra a2): allocates size + a2 from the
 *     game heap (08910A48), reads the file into it, stores the size in *a1, returns the buffer
 *     (0x891448c.c:12-20). Callers that matter here: 088B40DC with ("NEWGAME.XML", &size, 1), which
 *     then writes buf[size] = 0 (0x88b40dc.c:19-21; the name is built and upper-cased by 088F6B30,
 *     0x88f6b30.c / 0x88ff200.c); the same for "GAMEOPTIONS.XML" and "EXTRAOPTIONS.XML" (0x88b4224.c:27,33);
 *     088F6884 with ("Strings.<Lang>", 0, 0) (0x88f6884.c:12-13).
 *     Ours asks for a2 + slack, then edits the bytes the game read (our rows / our texts) inside
 *     that same allocation: no new guest allocation, nothing of the game shipped.
 *   088C8CB0 TOGGLEBUTTON constructor (obj a0, xml parser a1: 088B3958 calls it so, 0x88b3958.c:48-50):
 *     the type +0x1EC starts at 9 and is set from the "toggletype" attribute by a fixed list of 8 names
 *     (0x88c8cb0.c:21,34-46). The parser's current tag text is inline at parser +0xC (0889CBA0 searches
 *     param_1 + 0xC, 0x889cba0.c:10), up to its next field +0x5E8 (0x889c5f0.c:12). Ours runs the original,
 *     then a type left at 9 whose toggletype is "portcamera" becomes PORT_TOGGLE_CAMERA.
 *   088C8F68 get / 088C9288 set (widget a0, value byte a1): switch on +0x1EC, cases 0..7 only
 *     (0x88c8f68.c:9-33, 0x88c9288.c:6-30). Ours handles PORT_TOGGLE_CAMERA and calls the original for
 *     everything else. Input, value text and sound stay the game's (088C9360 flips get() through set(),
 *     0x88c9360.c:12-14; 088C90FC reads get() on enable, 0x88c90fc.c:27-29).
 *   088C8130 slider read (widget a0) / 088C8334 slider write (widget a0): switch on the type +0x1FC; type 2
 *     (brightness) reads 08885874 into +0x1EC (int 0..4) and +0x1E4 = that * 0.25 (the knob), and writes
 *     +0x1EC through 08885650 (0x88c8130.c:21-24, 0x88c8334.c:17-19). Our Camera speed rows are type 2
 *     sliders too (5 positions, 088C8438 steps / clamps +0x1EC, 0x88c8438.c); a widget whose id hash +0x30
 *     (0889BD24 of the id, 0x88b23d0.c:47-50) is one of ours reads / writes our setting instead, every other
 *     slider calls the original. Enable (088C81EC) and the step input (088C8534) call these two.
 * Guest memory written: the file buffer the game just allocated (within its size) and the size word
 * the caller passed; the widget's +0x1EC only for our own widget; for our own speed sliders +0x1EC and
 * +0x1E4 (read: the id hash +0x30 of every slider read / written, +0x1EC of ours). */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native/port_options.h"

void native_reference_0891448C(void);
void native_reference_088C8CB0(void);
void native_reference_088C8F68(void);
void native_reference_088C9288(void);
void native_reference_088C8130(void);
void native_reference_088C8334(void);

#define PO_TOGGLE_TYPE   0x1ECu   /* TOGGLEBUTTON +0x1EC: the type (0x88c8cb0.c:21) */
#define PO_TOGGLE_NONE   9u       /* its default: no type name matched (0x88c8cb0.c:21) */
#define PO_PARSER_TAG    0xCu     /* the parser's current tag text (0x889cba0.c:10) */
#define PO_PARSER_TAG_N  0x5DCu   /* to the parser's +0x5E8 (0x889c5f0.c:12) */
#define PO_WIDGET_IDHASH 0x30u    /* any widget +0x30: 0889BD24 hash of its id (0x88b23d0.c:47-50) */
#define PO_SLIDER_VALUE  0x1E4u   /* SLIDERBUTTON +0x1E4: float 0..1, the knob (0x88c81c0.c) */
#define PO_SLIDER_STEP   0x1ECu   /* SLIDERBUTTON +0x1EC: int 0..4 of a type-2 slider (0x88c8438.c) */

static uint32_t po_r32(uint32_t a) { const uint32_t *p = psp_mem_ptr(a, 4); return p ? *p : 0u; }
static void po_w32(uint32_t a, uint32_t v) { uint32_t *p = psp_mem_ptr(a, 4); if (p) { *p = v; psp_mem_mark_write(a, 4); } }
/* a guest C string into s (cap bytes); 0 = not readable or too long */
static int po_str(uint32_t a, char *s, size_t cap)
{
    for (size_t i = 0; i < cap; i++) {
        const char *c = psp_mem_ptr(a + (uint32_t)i, 1);
        if (!c) return 0;
        s[i] = *c;
        if (!*c) return 1;
    }
    return 0;
}

static const char *const po_xml_name[] = { "?", "newgame.xml", "?", "gameoptions.xml", "extraoptions.xml" };
static void po_xml(int kind, uint32_t buf, uint32_t size_at, uint32_t slack)
{
    const uint32_t n = po_r32(size_at);
    char *p = psp_mem_ptr(buf, n + slack);
    char *out = p ? malloc(n + slack) : NULL;
    if (!out) { fprintf(stderr, "PORT_OPTIONS %s not edited (buffer)\n", po_xml_name[kind]); return; }
    const size_t m = port_options_edit_xml(kind, p, n, out, n + slack);
    if (m) {
        memcpy(p, out, m);
        psp_mem_mark_write(buf, (uint32_t)m);
        po_w32(size_at, (uint32_t)m);   /* 088B40DC then writes buf[m] = 0: inside size + 1 + slack */
    }
    free(out);
    fprintf(stderr, "PORT_OPTIONS %s %s (%u -> %u bytes)\n", po_xml_name[kind], m ? "rows added" : "NOT edited: anchors not found", (unsigned)n, (unsigned)(m ? m : n));
}

static const uint8_t *po_at(void *ctx, size_t off, size_t n) { return psp_mem_ptr(*(uint32_t *)ctx + (uint32_t)off, (uint32_t)n); }
static void po_strings(uint32_t buf, uint32_t slack, int lang)
{
    const size_t len = port_options_strings_length(po_at, &buf);
    uint8_t *p = len ? psp_mem_ptr(buf, (uint32_t)(len + slack)) : NULL;
    const size_t m = p ? port_options_edit_strings(p, len, len + slack, lang) : 0;
    if (m) psp_mem_mark_write(buf, (uint32_t)m);
    fprintf(stderr, "PORT_OPTIONS strings lang=%d %s (%u -> %u bytes)\n", lang, m ? "texts added" : "NOT edited", (unsigned)len, (unsigned)m);
}

void psp_func_0891448C(void)
{
    const uint32_t path_at = psp_cpu.r[4], size_at = psp_cpu.r[5];
    char path[96];
    int lang = 0;
    const int kind = po_str(path_at, path, sizeof path) ? port_options_file_kind(path, &lang) : PORT_FILE_OTHER;
    const int xml = kind != PORT_FILE_OTHER && kind != PORT_FILE_STRINGS;
    if (kind == PORT_FILE_OTHER || (xml && !size_at)) { native_reference_0891448C(); return; }
    const uint32_t slack = xml ? PORT_XML_SLACK : PORT_STRINGS_SLACK;
    psp_cpu.r[6] += slack;   /* the extra bytes the original adds to the allocation (0x891448c.c:17) */
    native_reference_0891448C();
    const uint32_t buf = psp_cpu.r[2];
    if (!buf) return;
    if (xml) po_xml(kind, buf, size_at, slack);
    else po_strings(buf, slack, lang);
}

void psp_func_088C8CB0(void)
{
    const uint32_t w = psp_cpu.r[4], parser = psp_cpu.r[5];
    native_reference_088C8CB0();   /* v0 = w, as the original returns it (0x88c8cb0.c:71) */
    if (po_r32(w + PO_TOGGLE_TYPE) != PO_TOGGLE_NONE) return;
    const char *tag = psp_mem_ptr(parser + PO_PARSER_TAG, PO_PARSER_TAG_N);
    if (!tag || !memchr(tag, 0, PO_PARSER_TAG_N)) return;
    if (port_options_toggle_type(tag) == PORT_TOGGLE_CAMERA) po_w32(w + PO_TOGGLE_TYPE, PORT_TOGGLE_CAMERA);
}

void psp_func_088C8F68(void)
{
    if (po_r32(psp_cpu.r[4] + PO_TOGGLE_TYPE) != PORT_TOGGLE_CAMERA) { native_reference_088C8F68(); return; }
    psp_cpu.r[2] = (uint32_t)sho_port_camera_free();
}

void psp_func_088C9288(void)
{
    if (po_r32(psp_cpu.r[4] + PO_TOGGLE_TYPE) != PORT_TOGGLE_CAMERA) { native_reference_088C9288(); return; }
    sho_port_set_camera_free((psp_cpu.r[5] & 0xFFu) != 0u);   /* the value is a byte (0x88c9288.c:3) */
}

/* slider read: ours = step and knob from our setting, as the type-2 branch fills them from 08885874 */
void psp_func_088C8130(void)
{
    const uint32_t w = psp_cpu.r[4];
    if (!port_options_is_speed_slider(po_r32(w + PO_WIDGET_IDHASH))) { native_reference_088C8130(); return; }
    const int step = sho_port_camera_speed_step();
    const float knob = (float)step * 0.25f;
    uint32_t bits;
    memcpy(&bits, &knob, 4);
    po_w32(w + PO_SLIDER_STEP, (uint32_t)step);
    po_w32(w + PO_SLIDER_VALUE, bits);
}

/* slider write: ours = the step into our setting (088C8438 keeps it in 0..4) */
void psp_func_088C8334(void)
{
    const uint32_t w = psp_cpu.r[4];
    if (!port_options_is_speed_slider(po_r32(w + PO_WIDGET_IDHASH))) { native_reference_088C8334(); return; }
    sho_port_set_camera_speed_step((int)po_r32(w + PO_SLIDER_STEP));
}
