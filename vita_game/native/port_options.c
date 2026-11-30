/* Port options (pure C): the Camera setting and the run-time edits that show it, and the game's own noise
 * filter, in the game's option screens.
 *
 * Nothing of the game is shipped: the player's own newgame.xml / gameoptions.xml / extraoptions.xml and
 * Strings.<Lang> come from SH.ARC and get our rows / our texts added while the game reads them
 * (port_options_guest.c wraps the reader, REA 0891448C). How the game uses them (REA pseudocode,
 * sho-rea-decomp/seeded/functions):
 *   - the screens: 088B4224 -> 088B40DC(mgr, "newgame" / "gameoptions" / "extraoptions") (0x88b4224.c:12,27,33);
 *     088B40DC reads the whole file with 0891448C(path, &size, 1) and writes a 0 at buf[size]
 *     (0x88b40dc.c:19-21), then parses it; widgets are heap objects per tag (088B3958), appended to the
 *     screen's child list in file order (088B2358) and drawn in that order (088B27B4).
 *   - attributes are found by a plain strstr of the name in the tag text, value = between the next
 *     two '"' (0889CBA0, 0x889cba0.c:9-16): our tags keep the game's attribute order (id first), none of
 *     our values contains an attribute name, and an attribute we add to a game tag is refused when its
 *     name occurs anywhere in that tag already.
 *   - unlock_completegame="true" (any widget, 0x88b23d0.c:90 -> +0x178): on enable the widget is locked
 *     while the game's stat 9 (DAT_08D8AD18[9], 0x8884b64.c) is <= 0 (0x88b297c.c:9-11); a locked widget
 *     is drawn with alpha 100 (0x88b9420.c: +0x11 -> local_2d = 100) and navigation refuses to move onto
 *     it with a sound (0x88b2aac.c: target +0x11). Stat 9 = games completed (guess from its use).
 *   - text colour (B48): the font keeps a POINTER to the last colour and replaces it only when the new
 *     colour's bytes differ (0892B68C -> 0892AFFC, 0x892b68c.c:12-15); the glyphs read the colour through
 *     it while drawing (0x892b998.c, param_3[0x8f]). A button label passes a stack local (088B9420
 *     local_30), a textbox its own field +0x174 (088C8B54). So a textbox drawn right after a label of the
 *     same colour draws with the label's dead stack slot: our CLASSIC was drawn after the unfocused
 *     Brightness label, both 0x9D9D9DFF -> near black. Our rows therefore use colours no game row uses
 *     (one step off in one channel, not visible): a textbox of ours never equals the label before it.
 *   - Strings.<Lang>: 088F6884 reads it with 0891448C(path, NULL, 0) (0x88f6884.c:12-13): u32 2, u32 count,
 *     count x {u32 hash, u32 offset in UTF-16 units from the text start}, the texts; the loader turns
 *     every offset into a pointer and keeps the count from the file (0x88f6884.c:14-27). A lookup is a
 *     linear search over count pairs (0x88f698c.c); the key hash is h = h*33 ^ lowercase(c) (0x88f6cdc.c).
 *     Every text starts with 01 01: the font's code 1 with argument 1-1 = 0 = "back to the default
 *     colour" (0x892b0e8.c:95-107); ours do too. The noise row's label in the New Game screen is the
 *     game's own ui_options_noise text of the same table, re-cased like the screen's other labels.
 * Setting: ux0:data/sho_native/port_options.txt, "camera=classic" or "camera=free" (default Classic) and
 * "camspeed=1".."5" (default 3 = the stick speed before the option), the free camera's right-stick speed. The
 * speed rows are SLIDERBUTTONs with slidertype "brightness": the game's own 5-position int slider (+0x1EC
 * 0..4, knob at +0x1E4 = step * 0.25, 088C8438 steps and clamps it, 0x88c8438.c); port_options_guest.c
 * sends their read / write (088C8130 / 088C8334) to our setting, picked by the widget's id hash.
 * The noise filter is not ours: its rows use the game's toggletype "noisefilter" (088C8F68/088C9288 case 5
 * -> 088858C8 / 088855F0 = 0x089EF418 and the renderer's copy 0x089F54F2), the same byte the Extra Options
 * row writes, saved per save as "Nse" (0x88859ac.c, 0x8885f40.c). */
#include "port_options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
/* no <uchar.h> in the Vita SDK (hd8 build): u"" literals are arrays of uint_least16_t in C11 */

/* ---- the setting ---- */
#define PORT_OPTIONS_PATH "ux0:data/sho_native/port_options.txt"
#ifdef PORT_OPTIONS_HOST_TEST
#undef PORT_OPTIONS_PATH
#define PORT_OPTIONS_PATH "port_options_test.txt"
#endif

static struct { int loaded; int camera_free; int speed; } po;   /* speed 0..4, the file's camspeed 1..5 */
#define PO_SPEED_DEFAULT 2   /* step 3 = the speed before this option (CAM3P_TURN as it was) */

static void po_load(void)
{
    po.loaded = 1;
    po.camera_free = 0;
    po.speed = PO_SPEED_DEFAULT;
    FILE *f = fopen(PORT_OPTIONS_PATH, "rb");
    if (f) {
        char line[128];
        while (fgets(line, sizeof line, f)) {
            if (!strncasecmp(line, "camera=", 7)) po.camera_free = !strncasecmp(line + 7, "free", 4);
            if (!strncasecmp(line, "camspeed=", 9) && line[9] >= '1' && line[9] < '1' + PORT_CAMSPEED_STEPS) po.speed = line[9] - '1';
        }
        fclose(f);
    }
    fprintf(stderr, "PORT_OPTIONS camera=%s camspeed=%d (%s%s)\n", po.camera_free ? "free" : "classic", po.speed + 1, PORT_OPTIONS_PATH, f ? "" : " missing: default");
}
static void po_save(void)
{
    FILE *f = fopen(PORT_OPTIONS_PATH, "wb");
    if (!f) { fprintf(stderr, "PORT_OPTIONS write failed: %s\n", PORT_OPTIONS_PATH); return; }
    fprintf(f, "camera=%s\ncamspeed=%d\n", po.camera_free ? "free" : "classic", po.speed + 1);
    fclose(f);
}
int sho_port_camera_free(void)
{
    if (!po.loaded) po_load();
    return po.camera_free;
}
void sho_port_set_camera_free(int free_cam)
{
    if (!po.loaded) po_load();
    free_cam = free_cam != 0;
    if (free_cam == po.camera_free) return;
    po.camera_free = free_cam;
    po_save();
    fprintf(stderr, "PORT_OPTIONS camera=%s (saved)\n", free_cam ? "free" : "classic");
}
int sho_port_camera_speed_step(void)
{
    if (!po.loaded) po_load();
    return po.speed;
}
void sho_port_set_camera_speed_step(int step)
{
    if (!po.loaded) po_load();
    step = step < 0 ? 0 : step >= PORT_CAMSPEED_STEPS ? PORT_CAMSPEED_STEPS - 1 : step;
    if (step == po.speed) return;
    po.speed = step;
    po_save();
    fprintf(stderr, "PORT_OPTIONS camspeed=%d (saved)\n", step + 1);
}
/* asked by frame_mc/cam3p.inc on every pose: one table read */
float sho_port_camera_speed(void)
{
    static const float k[PORT_CAMSPEED_STEPS] = { 0.5f, 0.75f, 1.0f, 1.35f, 1.75f };
    if (!po.loaded) po_load();
    return k[po.speed];
}
/* 0889BD24 (0x889bd24.c): h = h * 7 ^ (signed char)(c & 0xDF) ^ h >> 29, over the whole id */
static uint32_t po_id_hash(const char *s)
{
    uint32_t h = 0;
    for (; *s; s++) h = h * 7u ^ (uint32_t)(int32_t)(signed char)(*s & 0xDF) ^ h >> 29;
    return h;
}

/* ---- which file ---- */
static const char *const po_lang_suffix[PORT_LANG_COUNT] = { "Eng", "Fre", "Ger", "Ita", "Spa", "Jap" };

int port_options_file_kind(const char *path, int *lang)
{
    const char *base = path;
    for (const char *s = path; *s; s++) if (*s == '/' || *s == '\\' || *s == ':') base = s + 1;
    /* 088F6B30 builds "<name>[<Lang>].xml" and upper-cases it (0x88f6b30.c, 0x88ff200.c): NEWGAME.XML */
    if (!strcasecmp(base, "newgame.xml")) return PORT_FILE_NEWGAME_XML;
    if (!strcasecmp(base, "gameoptions.xml")) return PORT_FILE_GAMEOPTIONS_XML;
    if (!strcasecmp(base, "extraoptions.xml")) return PORT_FILE_EXTRAOPTIONS_XML;
    /* 088F6884: "Strings.%s" with the language's name (0x88f6884.c:12) */
    if (!strncasecmp(base, "Strings.", 8)) {
        for (int k = 0; k < PORT_LANG_COUNT; k++)
            if (!strcasecmp(base + 8, po_lang_suffix[k])) { if (lang) *lang = k; return PORT_FILE_STRINGS; }
    }
    return PORT_FILE_OTHER;
}

/* ---- XML edits ---- */
typedef struct { const char *t; size_t n; } po_text;

/* the only occurrence of needle in [a, b), whole (preceded by whitespace when ws); NULL if none or several */
static const char *po_find1(const char *a, const char *b, const char *needle, int ws)
{
    const size_t k = strlen(needle);
    const char *hit = NULL;
    for (const char *s = a; s + k <= b; s++) {
        if (memcmp(s, needle, k)) continue;
        if (ws && (s == a || !(s[-1] == ' ' || s[-1] == '\t' || s[-1] == '\r' || s[-1] == '\n'))) continue;
        if (hit) return NULL;
        hit = s;
    }
    return hit;
}
/* the element <TAG id="ID" ... /> as [*e0, *e1) */
static int po_element(po_text x, const char *id, const char **e0, const char **e1)
{
    char key[96];
    snprintf(key, sizeof key, "id=\"%s\"", id);
    const char *at = po_find1(x.t, x.t + x.n, key, 1);
    if (!at) return 0;
    const char *s = at;
    while (s > x.t && *s != '<') s--;
    if (*s != '<') return 0;
    const char *e = at;
    while (e < x.t + x.n && *e != '>') e++;
    if (e >= x.t + x.n) return 0;
    *e0 = s; *e1 = e + 1;
    return 1;
}
/* an attribute's value inside an element, as [*v0, *v1) */
static int po_attr(const char *e0, const char *e1, const char *name, const char **v0, const char **v1)
{
    char key[64];
    snprintf(key, sizeof key, "%s=\"", name);
    const char *at = po_find1(e0, e1, key, 1);
    if (!at) return 0;
    const char *v = at + strlen(key), *q = v;
    while (q < e1 && *q != '"') q++;
    if (q >= e1) return 0;
    *v0 = v; *v1 = q;
    return 1;
}

/* the edits of one file: text replacements at positions of the input, applied in text order */
#define PO_MAX_EDITS 48
#define PO_POOL      6144
typedef struct { const char *at; size_t cut; size_t put, putn; int seq; } po_edit;
typedef struct {
    po_text x;
    po_edit ed[PO_MAX_EDITS];
    int n, ok;
    size_t used;
    char pool[PO_POOL];
} po_job;

static void po_put(po_job *j, const char *at, size_t cut, const char *put)
{
    const size_t k = strlen(put);
    if (!j->ok || j->n >= PO_MAX_EDITS || j->used + k > PO_POOL) { j->ok = 0; return; }
    memcpy(j->pool + j->used, put, k);
    j->ed[j->n] = (po_edit){ at, cut, j->used, k, j->n };
    j->used += k;
    j->n++;
}
/* set an existing attribute's value */
static void po_set(po_job *j, const char *id, const char *name, const char *value)
{
    const char *e0, *e1, *v0, *v1;
    if (po_element(j->x, id, &e0, &e1) && po_attr(e0, e1, name, &v0, &v1)) po_put(j, v0, (size_t)(v1 - v0), value);
    else j->ok = 0;
}
/* an element's ypos (decimal) */
static int po_get_y(po_job *j, const char *id)
{
    const char *e0, *e1, *v0, *v1;
    if (!j->ok || !po_element(j->x, id, &e0, &e1) || !po_attr(e0, e1, "ypos", &v0, &v1) || v1 == v0 || v1 - v0 > 5) { j->ok = 0; return 0; }
    int y = 0;
    for (const char *c = v0; c < v1; c++) {
        if (*c < '0' || *c > '9') { j->ok = 0; return 0; }
        y = y * 10 + (*c - '0');
    }
    return y;
}
static void po_dy(po_job *j, const char *id, int dy)
{
    const int y = po_get_y(j, id);
    char num[16];
    if (!j->ok || y + dy < 0) { j->ok = 0; return; }
    snprintf(num, sizeof num, "%d", y + dy);
    po_set(j, id, "ypos", num);
}
/* a new attribute at the end of a game element; refused when the name occurs anywhere in the tag
 * (0889CBA0 would then read the first occurrence, not ours) */
static void po_add_attr(po_job *j, const char *id, const char *name, const char *value)
{
    const char *e0, *e1;
    if (!j->ok || !po_element(j->x, id, &e0, &e1)) { j->ok = 0; return; }
    const size_t k = strlen(name);
    for (const char *s = e0; s + k <= e1; s++) if (!memcmp(s, name, k)) { j->ok = 0; return; }
    const char *at = e1 - 1;               /* the '>' */
    if (at > e0 && at[-1] == '/') at--;    /* before "/>" */
    char put[160];
    if (snprintf(put, sizeof put, " %s=\"%s\" ", name, value) >= (int)sizeof put) { j->ok = 0; return; }
    po_put(j, at, 0, put);
}
/* a snippet on its own lines before the line that holds the element's '<' (id), or before </SCREEN> (id NULL) */
static void po_before(po_job *j, const char *id, const char *snippet)
{
    const char *e0, *e1;
    if (!j->ok) return;
    if (id) { if (!po_element(j->x, id, &e0, &e1)) { j->ok = 0; return; } }
    else if (!(e0 = po_find1(j->x.t, j->x.t + j->x.n, "</SCREEN>", 0))) { j->ok = 0; return; }
    while (e0 > j->x.t && (e0[-1] == '\t' || e0[-1] == ' ')) e0--;
    po_put(j, e0, 0, snippet);
}
static int po_cmp(const void *a, const void *b)
{
    const po_edit *x = a, *y = b;
    if (x->at != y->at) return x->at < y->at ? -1 : 1;
    return (x->seq > y->seq) - (x->seq < y->seq);
}
static size_t po_finish(po_job *j, char *out, size_t cap)
{
    if (!j->ok || !j->n) return 0;
    qsort(j->ed, (size_t)j->n, sizeof j->ed[0], po_cmp);
    size_t o = 0;
    const char *p = j->x.t;
    for (int i = 0; i < j->n; i++) {
        const po_edit *e = &j->ed[i];
        if (e->at < p) return 0;   /* overlapping edits */
        const size_t keep = (size_t)(e->at - p);
        if (o + keep + e->putn > cap) return 0;
        memcpy(out + o, p, keep); o += keep;
        memcpy(out + o, j->pool + e->put, e->putn); o += e->putn;
        p = e->at + e->cut;
    }
    const size_t rest = (size_t)(j->x.t + j->x.n - p);
    if (o + rest > cap) return 0;
    memcpy(out + o, p, rest);
    return o + rest;
}
static int po_has(po_text x, const char *id) { const char *a, *b; return po_element(x, id, &a, &b); }

/* our rows in the New Game screen: the same widget kinds, sizes and attributes (in the same order) as the
 * game's rows: the toggles as subtitles (TEXTBOX newgame_sub_toggle_text, IMAGE newgame_sub_left/rightarrow,
 * TOGGLEBUTTON newgame_options_subtitles), the speed slider as brightness (IMAGE newgame_brightness_sldr /
 * _image, IMAGE newgame_light_left/rightarrow, SLIDERBUTTON newgame_options_lighting). Colours: the game's
 * rows are 0xFFFFFFFF focused / 0x9D9D9DFF not; ours are one step off in one channel each (Camera blue,
 * Speed green, Noise red), so no textbox of ours follows a label of equal colour (B48, see the top). */
#define NG_SUB    "newgame_options_subtitles"
#define NG_LIGHT  "newgame_options_lighting"
#define NG_CAM    "newgame_options_camera"
#define NG_SPEED  "newgame_options_camspeed"
#define NG_NOISE  "newgame_options_noise"
#define NG_PITCH  40   /* five rows: the retail pitch 46 would end at 252 of 272 */
static int ng_row(char *out, size_t cap, const char *tb, const char *str, const char *la, const char *ra, int y)
{
    return snprintf(out, cap,
        "\t\t<TEXTBOX id=\"%s\" xpos=\"290\" ypos=\"%d\" width=\"117\" height=\"1\" colour=\"0xFFFFFFFF\""
        " string=\"%s\" textsize=\"9.0\" textoffx=\"0\" textoffy=\"0\" justification=\"centre\" />\n"
        "\t\t<IMAGE id=\"%s\" xpos=\"273\" ypos=\"%d\" width=\"9\" height=\"16\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_arrow.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n"
        "\t\t<IMAGE id=\"%s\" xpos=\"413\" ypos=\"%d\" width=\"9\" height=\"16\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_arrow.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" rotation=\"-3.141592\" />\n",
        tb, y, str, la, y - 5, ra, y - 5);   /* arrows 5 above the row, as the subtitles row's (109 against 114) */
}
static int ng_toggle(char *out, size_t cap, const char *id, int y, const char *up, const char *down, const char *colour,
                     const char *add, const char *string, const char *type, const char *tb, const char *on, const char *off)
{
    return snprintf(out, cap,
        "\t\t<TOGGLEBUTTON id=\"%s\" xpos=\"45\" ypos=\"%d\" width=\"217\" height=\"10\" colour=\"%s\""
        " onup=\"%s\" ondown=\"%s\" oncross=\"" NG_LIGHT "\" oncircle=\"" NG_SUB "\""
        " string=\"%s\" textsize=\"9.0\" justification=\"left\" renderbuttonbox=\"false\" addcolour=\"%s\""
        " toggletype=\"%s\" toggletextbox=\"%s\" ontext=\"%s\" offtext=\"%s\" ignorecross=\"true\""
        " renderoptionscol=\"true\" renderbrackets=\"false\" />\n",
        id, y, colour, up, down, string, add, type, tb, on, off);
}
/* the speed row: slidertype "brightness" is the game's 5-position int slider (0..4, 0x88c8438.c); our
 * id makes 088C8130 / 088C8334 read and write our setting instead (port_options_guest.c). No brightbox. */
static int ng_speed(char *out, size_t cap, int y)
{
    return snprintf(out, cap,
        "\t\t<IMAGE id=\"newgame_camspeed_sldr\" xpos=\"291\" ypos=\"%d\" width=\"117\" height=\"6\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_options_slider.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n"
        "\t\t<IMAGE id=\"newgame_camspeed_image\" xpos=\"286\" ypos=\"%d\" width=\"15\" height=\"15\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_options_slider_control.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n"
        "\t\t<IMAGE id=\"newgame_camspeed_leftarrow\" xpos=\"273\" ypos=\"%d\" width=\"9\" height=\"16\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_arrow.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n"
        "\t\t<IMAGE id=\"newgame_camspeed_rightarrow\" xpos=\"413\" ypos=\"%d\" width=\"9\" height=\"16\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_arrow.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" rotation=\"-3.141592\" />\n",
        y, y - 4, y - 5, y - 5);   /* as brightness: bar 160, knob 156, arrows 155 */
}
static int ng_speed_button(char *out, size_t cap, int y)
{
    return snprintf(out, cap,
        "\t\t<SLIDERBUTTON id=\"" NG_SPEED "\" xpos=\"45\" ypos=\"%d\" width=\"217\" height=\"10\" colour=\"0xFFFEFFFF\""
        " onup=\"" NG_CAM "\" ondown=\"" NG_NOISE "\" oncross=\"" NG_LIGHT "\" oncircle=\"" NG_SUB "\""
        " string=\"ui_port_camspeed\" textsize=\"9.0\" justification=\"left\" renderbuttonbox=\"false\" addcolour=\"0x9D9E9DFF\""
        " slidertype=\"brightness\" sliderimage=\"newgame_camspeed_image\" minxslider=\"286\" maxxslider=\"395\" />\n", y);
}
static size_t po_newgame(po_job *j, char *out, size_t cap)
{
    if (po_has(j->x, NG_CAM) || po_has(j->x, NG_NOISE) || po_has(j->x, NG_SPEED)) return 0;   /* already there */
    /* retail: subtitles y114, brightness y160. New: five rows at NG_PITCH, centred where the two were
     * (137): subtitles 57, camera 97, camera speed 137, noise 177, brightness 217 */
    const int sub_y = po_get_y(j, NG_SUB), light_y = po_get_y(j, NG_LIGHT);
    const int c = (sub_y + light_y) / 2, y0 = c - 2 * NG_PITCH;
    if (!j->ok || light_y - sub_y < 20 || light_y - sub_y > 80 || y0 < 40 || c + 2 * NG_PITCH > 230) return 0;
    const int cam_y = y0 + NG_PITCH, speed_y = y0 + 2 * NG_PITCH, noise_y = y0 + 3 * NG_PITCH, light_new = y0 + 4 * NG_PITCH;
    static const char *const sub_parts[] = { NG_SUB, "newgame_sub_toggle_text", "newgame_sub_leftarrow", "newgame_sub_rightarrow" };
    static const char *const light_parts[] = { NG_LIGHT, "newgame_brightness_sldr", "newgame_brightness_image", "newgame_light_leftarrow", "newgame_light_rightarrow" };
    for (unsigned i = 0; i < sizeof sub_parts / sizeof sub_parts[0]; i++) po_dy(j, sub_parts[i], y0 - sub_y);
    for (unsigned i = 0; i < sizeof light_parts / sizeof light_parts[0]; i++) po_dy(j, light_parts[i], light_new - light_y);
    /* navigation: subtitles -> camera -> speed -> noise -> brightness (the rest of the game's rows is left as it is) */
    po_set(j, NG_SUB, "ondown", NG_CAM);
    po_set(j, NG_LIGHT, "onup", NG_NOISE);
    /* our rows before the screen's end tag: the value texts and pictures, then the three buttons */
    char snip[4096];
    size_t k = 0;
    int r = ng_row(snip, sizeof snip, "newgame_cam_toggle_text", "ui_port_camera_classic", "newgame_cam_leftarrow", "newgame_cam_rightarrow", cam_y);
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    k += (size_t)r;
    r = ng_speed(snip + k, sizeof snip - k, speed_y);
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    k += (size_t)r;
    r = ng_row(snip + k, sizeof snip - k, "newgame_noise_toggle_text", "ui_options_on", "newgame_noise_leftarrow", "newgame_noise_rightarrow", noise_y);
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    k += (size_t)r;
    r = ng_toggle(snip + k, sizeof snip - k, NG_CAM, cam_y, NG_SUB, NG_SPEED, "0xFFFFFEFF", "0x9D9D9EFF",
                  "ui_port_camera", "portcamera", "newgame_cam_toggle_text", "ui_port_camera_free", "ui_port_camera_classic");
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    k += (size_t)r;
    r = ng_speed_button(snip + k, sizeof snip - k, speed_y);
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    k += (size_t)r;
    /* the game's noise filter (toggletype noisefilter = type 5, 0x88c8cb0.c table), its ON / OFF texts */
    r = ng_toggle(snip + k, sizeof snip - k, NG_NOISE, noise_y, NG_SPEED, NG_LIGHT, "0xFEFFFFFF", "0x9E9D9DFF",
                  "ui_port_noise", "noisefilter", "newgame_noise_toggle_text", "ui_options_on", "ui_options_off");
    if (r <= 0 || (size_t)r >= sizeof snip - k) return 0;
    po_before(j, NULL, snip);
    return po_finish(j, out, cap);
}

/* gameoptions.xml: EXTRA OPTIONS open before completion. Retail: ... CONTROLS y183, ACCOLADES y208 and
 * EXTRA OPTIONS y233, both unlock_completegame. EXTRA OPTIONS moves up to 208 and opens; ACCOLADES
 * (still locked) goes under it, so the way down from CONTROLS no longer meets a locked row first. */
#define GO_CONTROLS "game_options_controls"
#define GO_ACCOL    "game_options_accolades"
#define GO_EXTRA    "game_options_extra_options"
static size_t po_gameoptions(po_job *j, char *out, size_t cap)
{
    const int ya = po_get_y(j, GO_ACCOL), ye = po_get_y(j, GO_EXTRA);
    if (!j->ok || ye <= ya) return 0;   /* already swapped */
    char num[16];
    snprintf(num, sizeof num, "%d", ya); po_set(j, GO_EXTRA, "ypos", num);
    snprintf(num, sizeof num, "%d", ye); po_set(j, GO_ACCOL, "ypos", num);
    po_set(j, GO_CONTROLS, "ondown", GO_EXTRA);
    po_set(j, GO_EXTRA, "onup", GO_CONTROLS);
    po_set(j, GO_EXTRA, "unlock_completegame", "false");
    po_add_attr(j, GO_EXTRA, "ondown", GO_ACCOL);
    po_set(j, GO_ACCOL, "onup", GO_EXTRA);
    po_set(j, GO_ACCOL, "ondown", "");   /* empty value = no target (0889CBA0 copies "", 0x88b23d0.c:79-84) */
    return po_finish(j, out, cap);
}

/* extraoptions.xml: CAMERA, CAMERA SPEED (ours) and NOISE FILTER (the game's) first and open; WALK/RUN,
 * EXTRA BLOOD, BLOODY FOOTSTEPS and the TORCH keep the game's completion lock (unlock_completegame, as on
 * the gameoptions rows). Retail rows: walkrun 58, blood 83, noise 108, footsteps 133 (pitch 25), torch 175
 * = footsteps + 42 (its frame 157..222 = torch - 18 covers the value column). Six rows at pitch 25 would
 * push the frame to 272; at EO_PITCH 22: camera 58, speed 80, noise 102, walkrun 124, blood 146,
 * footsteps 168, torch 210 (frame 192..257). Value textboxes are their row + 9 (walkrun_toggle_text 67);
 * the speed slider as gameoptions' sliders: bar row + 13, knob row + 7, x 317..426. */
#define EO_WALK   "extra_options_walkrun"
#define EO_BLOOD  "extra_options_extra_blood"
#define EO_NOISE  "extra_options_noise_filter"
#define EO_FOOT   "extra_options_bloody_footsteps"
#define EO_TORCH  "extra_options_torch"
#define EO_CAM    "extra_options_camera"
#define EO_SPEED  "extra_options_camspeed"
#define EO_CAM_TB "extra_cam_toggle_text"
#define EO_PITCH  22
static void po_sety(po_job *j, const char *id, int y)
{
    char num[16];
    snprintf(num, sizeof num, "%d", y);
    po_set(j, id, "ypos", num);
}
static size_t po_extraoptions(po_job *j, char *out, size_t cap)
{
    if (po_has(j->x, EO_CAM) || po_has(j->x, EO_CAM_TB) || po_has(j->x, EO_SPEED)) return 0;   /* already there */
    const int walk_y = po_get_y(j, EO_WALK), blood_y = po_get_y(j, EO_BLOOD), noise_y = po_get_y(j, EO_NOISE),
              foot_y = po_get_y(j, EO_FOOT), torch_y = po_get_y(j, EO_TORCH), tb_dy = po_get_y(j, "walkrun_toggle_text") - walk_y,
              p = blood_y - walk_y;
    if (!j->ok || p < 15 || p > 40 || noise_y != walk_y + 2 * p || foot_y != walk_y + 3 * p || torch_y <= foot_y) return 0;
    const int r_cam = walk_y, r_speed = walk_y + EO_PITCH, r_noise = walk_y + 2 * EO_PITCH, r_walk = walk_y + 3 * EO_PITCH,
              r_blood = walk_y + 4 * EO_PITCH, r_foot = walk_y + 5 * EO_PITCH, r_torch = r_foot + (torch_y - foot_y);
    if (r_torch - 18 + 65 > 262) return 0;   /* the torch frame (torch - 18, 65 high) must stay on the paper */
    /* the rows and their value texts */
    po_sety(j, EO_WALK, r_walk);   po_sety(j, "walkrun_toggle_text", r_walk + tb_dy);
    po_sety(j, EO_BLOOD, r_blood); po_sety(j, "extrablood_toggle_text", r_blood + tb_dy);
    po_sety(j, EO_NOISE, r_noise); po_sety(j, "noise_filter_toggle_text", r_noise + tb_dy);
    po_sety(j, EO_FOOT, r_foot);   po_sety(j, "bloody_footsteps_toggle_text", r_foot + tb_dy);
    static const char *const torch_parts[] = { EO_TORCH, "torch_leftarrow", "torch_rightarrow", "torch_frame", "torch_image" };
    for (unsigned i = 0; i < sizeof torch_parts / sizeof torch_parts[0]; i++) po_dy(j, torch_parts[i], r_torch - torch_y);
    /* navigation: camera - speed - noise - walkrun - blood - footsteps - torch */
    po_set(j, EO_NOISE, "onup", EO_SPEED);
    po_set(j, EO_NOISE, "ondown", EO_WALK);
    po_add_attr(j, EO_WALK, "onup", EO_NOISE);
    po_set(j, EO_BLOOD, "ondown", EO_FOOT);
    po_set(j, EO_FOOT, "onup", EO_BLOOD);
    /* the cursor starts on camera; the reward rows keep their lock */
    po_set(j, EO_WALK, "default_active", "false");
    static const char *const locked[] = { EO_WALK, EO_BLOOD, EO_FOOT, EO_TORCH };
    for (unsigned i = 0; i < sizeof locked / sizeof locked[0]; i++) po_add_attr(j, locked[i], "unlock_completegame", "true");
    /* our value text and slider pictures with the game's value texts, our buttons before the game's toggles:
     * the same attributes as the walkrun pair and gameoptions' music slider (0x000000FF texts are their own
     * colour here, no renderoptionscol) */
    char snip[2048];
    int r = snprintf(snip, sizeof snip,
        "\t\t<TEXTBOX id=\"" EO_CAM_TB "\" xpos=\"322\" ypos=\"%d\" width=\"117\" height=\"1\" colour=\"0x000000FF\""
        " string=\"ui_port_camera_classic\" textsize=\"7.0\" textoffx=\"0\" textoffy=\"0\" justification=\"centre\" />\n"
        "\t\t<IMAGE id=\"extra_camspeed_sldr\" xpos=\"320\" ypos=\"%d\" width=\"117\" height=\"6\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_options_slider.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n"
        "\t\t<IMAGE id=\"extra_camspeed_image\" xpos=\"317\" ypos=\"%d\" width=\"15\" height=\"15\" colour=\"0xFFFFFFFF\""
        " bgtexture=\"sho_options_slider_control.png\" textureu=\"0.0\" texturev=\"0.0\" texturew=\"1.0\" textureh=\"1.0\" />\n",
        r_cam + tb_dy, r_speed + 13, r_speed + 7);
    if (r <= 0 || (size_t)r >= sizeof snip) return 0;
    po_before(j, "walkrun_toggle_text", snip);
    r = snprintf(snip, sizeof snip,
        "\t\t<TOGGLEBUTTON id=\"" EO_CAM "\" default_active=\"true\" xpos=\"48\" ypos=\"%d\" width=\"214\" height=\"25\""
        " colour=\"0x9B0000FF\" ondown=\"" EO_SPEED "\" string=\"ui_port_camera_caps\" textsize=\"7.0\" textoffy=\"17\""
        " renderbuttonbox=\"false\" renderhighlight=\"true\" highlightheight=\"5\" hightlighttexture=\"sho_options_sel.png\""
        " fadefocus=\"true\" toggletype=\"portcamera\" toggletextbox=\"" EO_CAM_TB "\" ontext=\"ui_port_camera_free\""
        " offtext=\"ui_port_camera_classic\" />\n"
        "\t\t<SLIDERBUTTON id=\"" EO_SPEED "\" xpos=\"48\" ypos=\"%d\" width=\"214\" height=\"25\" colour=\"0x9B0000FF\""
        " onup=\"" EO_CAM "\" ondown=\"" EO_NOISE "\" string=\"ui_port_camspeed_caps\" textsize=\"7.0\" textoffy=\"17\""
        " renderbuttonbox=\"false\" renderhighlight=\"true\" highlightheight=\"3\" hightlighttexture=\"sho_options_sel.png\""
        " fadefocus=\"true\" slidertype=\"brightness\" sliderimage=\"extra_camspeed_image\" minxslider=\"317\" maxxslider=\"426\" />\n",
        r_cam, r_speed);
    if (r <= 0 || (size_t)r >= sizeof snip) return 0;
    po_before(j, EO_WALK, snip);
    return po_finish(j, out, cap);
}

/* our two speed sliders (their ids as 0889BD24 hashes them into widget +0x30) */
int port_options_is_speed_slider(uint32_t id_hash)
{
    return id_hash == po_id_hash(NG_SPEED) || id_hash == po_id_hash(EO_SPEED);
}

size_t port_options_edit_xml(int kind, const char *in, size_t n, char *out, size_t cap)
{
    po_job *j = calloc(1, sizeof *j);
    if (!j) return 0;
    j->x = (po_text){ in, n };
    j->ok = 1;
    size_t m = 0;
    if (kind == PORT_FILE_NEWGAME_XML) m = po_newgame(j, out, cap);
    else if (kind == PORT_FILE_GAMEOPTIONS_XML) m = po_gameoptions(j, out, cap);
    else if (kind == PORT_FILE_EXTRAOPTIONS_XML) m = po_extraoptions(j, out, cap);
    free(j);
    return m;
}
size_t port_options_edit_newgame(const char *in, size_t n, char *out, size_t cap)
{
    return port_options_edit_xml(PORT_FILE_NEWGAME_XML, in, n, out, cap);
}

/* ---- Strings.<Lang> ---- */
#define PO_ST_PREFIX u"\x01\x01"   /* font code 1, argument 1-1 = 0: the default colour (0x892b0e8.c:95-107) */
static const struct { const char *key; const uint_least16_t *text[PORT_LANG_COUNT]; } po_strings[] = {
    { "ui_port_camera", { PO_ST_PREFIX u"Camera", PO_ST_PREFIX u"Caméra", PO_ST_PREFIX u"Kamera",
                          PO_ST_PREFIX u"Telecamera", PO_ST_PREFIX u"Cámara", PO_ST_PREFIX u"カメラ" } },
    /* the option screens' labels are upper case (OPTIONS, NOISE FILTER, FILTRE BRUIT ...) */
    { "ui_port_camera_caps", { PO_ST_PREFIX u"CAMERA", PO_ST_PREFIX u"CAMÉRA", PO_ST_PREFIX u"KAMERA",
                               PO_ST_PREFIX u"TELECAMERA", PO_ST_PREFIX u"CÁMARA", PO_ST_PREFIX u"カメラ" } },
    /* the value texts upper case, as the game's own ON / OFF (ACTIVÉ, AN, ACCESI, ENCENDIDO) */
    { "ui_port_camera_classic", { PO_ST_PREFIX u"CLASSIC", PO_ST_PREFIX u"CLASSIQUE", PO_ST_PREFIX u"KLASSISCH",
                                  PO_ST_PREFIX u"CLASSICA", PO_ST_PREFIX u"CLÁSICA", PO_ST_PREFIX u"クラシック" } },
    { "ui_port_camera_free", { PO_ST_PREFIX u"FREE", PO_ST_PREFIX u"LIBRE", PO_ST_PREFIX u"FREI",
                               PO_ST_PREFIX u"LIBERA", PO_ST_PREFIX u"LIBRE", PO_ST_PREFIX u"フリー" } },
    /* the free camera's right-stick speed (a slider, no value text) */
    { "ui_port_camspeed", { PO_ST_PREFIX u"Camera speed", PO_ST_PREFIX u"Vitesse caméra", PO_ST_PREFIX u"Kameratempo",
                            PO_ST_PREFIX u"Velocità telecamera", PO_ST_PREFIX u"Velocidad cámara", PO_ST_PREFIX u"カメラ速度" } },
    { "ui_port_camspeed_caps", { PO_ST_PREFIX u"CAMERA SPEED", PO_ST_PREFIX u"VITESSE CAMÉRA", PO_ST_PREFIX u"KAMERATEMPO",
                                 PO_ST_PREFIX u"VELOCITÀ TELECAMERA", PO_ST_PREFIX u"VELOCIDAD CÁMARA", PO_ST_PREFIX u"カメラ速度" } },
};
#define PO_NSTR (sizeof po_strings / sizeof po_strings[0])
/* derived from the same table: the game's "ui_options_noise" (NOISE FILTER, FILTRE BRUIT, GERÄUSCHFILTER ...)
 * as a New Game label: the first letter kept, the rest lower case (Subtitles, Brightness ...) */
#define PO_NOISE_SRC "ui_options_noise"
#define PO_NOISE_KEY "ui_port_noise"
#define PO_DERIVED_MAX 64
static const uint_least16_t po_noise_fallback[] = PO_ST_PREFIX u"Noise filter";

/* 088F6CDC: lowercase A-Z, h = h * 33 ^ c (0x88f6cdc.c:10-19) */
static uint32_t po_hash(const char *s)
{
    uint32_t h = 0;
    for (; *s; s++) {
        int c = (signed char)*s;
        if (c > 0x40 && c < 0x5B) c += 0x20;
        h = h * 33u ^ (uint32_t)c;
    }
    return h;
}
static uint32_t po_rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void po_wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

size_t port_options_strings_length(const uint8_t *(*at)(void *ctx, size_t off, size_t n), void *ctx)
{
    const uint8_t *h = at(ctx, 0, 8);
    if (!h || po_rd32(h) != 2u) return 0;
    const uint32_t count = po_rd32(h + 4);
    if (!count || count > 0x10000u) return 0;
    const uint8_t *pairs = at(ctx, 8, 8u * count);
    if (!pairs) return 0;
    uint32_t last = 0;
    for (uint32_t i = 0; i < count; i++) { const uint32_t off = po_rd32(pairs + 8u * i + 4); if (off > last) last = off; }
    size_t a = 8u + 8u * count + 2u * (size_t)last;
    for (unsigned c = 0; c < 0x10000u; c++, a += 2) {
        const uint8_t *u = at(ctx, a, 2);
        if (!u) return 0;
        if (!u[0] && !u[1]) return a + 2;
    }
    return 0;
}

/* the noise label (0-terminated, units incl. the 0) from the game's text in buf, else the fallback */
static size_t po_noise_label(const uint8_t *buf, size_t len, uint32_t count, uint_least16_t *dst)
{
    const size_t text0 = 8u + 8u * count;
    const uint32_t want = po_hash(PO_NOISE_SRC);
    for (uint32_t i = 0; i < count; i++) {
        if (po_rd32(buf + 8u + 8u * i) != want) continue;
        size_t a = text0 + 2u * (size_t)po_rd32(buf + 8u + 8u * i + 4), u = 0;
        int letters = 0;
        for (; a + 2 <= len && u < PO_DERIVED_MAX - 1; a += 2) {
            uint_least16_t c = (uint_least16_t)(buf[a] | buf[a + 1] << 8);
            if (!c) break;
            if (c >= 0x20) {   /* 01 01 kept as it is */
                if (letters++ && ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))) c += 0x20;
            }
            dst[u++] = c;
        }
        if (a + 2 > len || u >= PO_DERIVED_MAX - 1 || !letters) break;   /* not a sane text: fallback */
        dst[u++] = 0;
        return u;
    }
    size_t u = 0;
    while ((dst[u] = po_noise_fallback[u]) != 0) u++;
    return u + 1;
}

size_t port_options_edit_strings(uint8_t *buf, size_t len, size_t cap, int lang)
{
    if (lang < 0 || lang >= PORT_LANG_COUNT || len < 8 || po_rd32(buf) != 2u) return 0;
    const uint32_t count = po_rd32(buf + 4);
    const size_t text0 = 8u + 8u * count;
    if (!count || text0 > len || ((len - text0) & 1u)) return 0;
    for (uint32_t i = 0; i < count; i++) {   /* a key of ours already in the table: leave the file alone */
        const uint32_t h = po_rd32(buf + 8u + 8u * i);
        if (h == po_hash(PO_NOISE_KEY)) return 0;
        for (unsigned s = 0; s < PO_NSTR; s++)
            if (h == po_hash(po_strings[s].key)) return 0;
    }
    uint_least16_t noise[PO_DERIVED_MAX];
    const size_t noise_units = po_noise_label(buf, len, count, noise);   /* read before anything moves */
    const unsigned nkeys = PO_NSTR + 1u;
    size_t add = 8u * nkeys + 2u * noise_units;
    for (unsigned s = 0; s < PO_NSTR; s++) {
        size_t u = 0; while (po_strings[s].text[lang][u]) u++;
        add += 2u * (u + 1u);
    }
    if (len + add > cap) return 0;
    /* the texts move up by our pairs; offsets count from the text start, so the game's stay valid */
    const size_t tlen = len - text0;
    memmove(buf + text0 + 8u * nkeys, buf + text0, tlen);
    uint8_t *t = buf + text0 + 8u * nkeys + tlen;
    size_t units = tlen / 2u;
    for (unsigned s = 0; s < nkeys; s++) {
        uint8_t *pair = buf + text0 + 8u * s;
        const uint_least16_t *c = s < PO_NSTR ? po_strings[s].text[lang] : noise;
        po_wr32(pair, po_hash(s < PO_NSTR ? po_strings[s].key : PO_NOISE_KEY));
        po_wr32(pair + 4, (uint32_t)units);
        for (;; c++) {
            t[0] = (uint8_t)(*c & 0xFFu); t[1] = (uint8_t)(*c >> 8); t += 2; units++;
            if (!*c) break;
        }
    }
    po_wr32(buf + 4, count + nkeys);
    return len + add;
}

/* ---- the toggle type ---- */
/* as 0889CBA0 reads "toggletype" (0x889cba0.c:9-16): the first occurrence of the name in the tag,
 * the value between the next two '"'; the game's own names are matched by 088C8CB0 (0x88c8cb0.c:34-46) */
int port_options_toggle_type(const char *tag)
{
    const char *a = strstr(tag, "toggletype");
    if (!a) return -1;
    const char *v = strchr(a, '"');
    if (!v) return -1;
    v++;
    const char *e = strchr(v, '"');
    if (!e) return -1;
    static const char ours[] = "portcamera";
    if ((size_t)(e - v) == sizeof ours - 1u && !memcmp(v, ours, sizeof ours - 1u)) return PORT_TOGGLE_CAMERA;
    return -1;
}
