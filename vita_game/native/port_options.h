/* Port options: settings the PSP game does not have, shown as rows of the game's own option screens.
 * Pure C (no PSP runtime header): the setting file, and the text edits made to the player's own
 * newgame.xml / gameoptions.xml / extraoptions.xml / Strings.<Lang> while the game loads them.
 * The guest boundary is port_options_guest.c. */
#ifndef SHO_PORT_OPTIONS_H
#define SHO_PORT_OPTIONS_H
#include <stddef.h>
#include <stdint.h>

/* ux0:data/sho_native/port_options.txt, lines "key=value". Read on the first call, written on a change.
 * Only the port's own settings live there; the noise filter row is the game's own option (toggletype
 * "noisefilter", saved in the game's save like the Extra Options row). */
int  sho_port_camera_free(void);           /* 1 = the port's free camera (frame_mc/cam3p.inc), 0 = Classic (the game's) */
void sho_port_set_camera_free(int free_cam);
/* "camspeed=1".."5" (default 3): the free camera's right-stick turn speed, a slider of 5 positions */
#define PORT_CAMSPEED_STEPS 5
int   sho_port_camera_speed_step(void);    /* 0..4 (the file's 1..5 minus 1) */
void  sho_port_set_camera_speed_step(int step);
float sho_port_camera_speed(void);         /* the stick turn-rate factor: 0.5 / 0.75 / 1 / 1.35 / 1.75 */
/* our SLIDERBUTTONs (slidertype "brightness" = the game's 5-step int slider, 0x88c8438.c) are told apart
 * from the game's Brightness by their id hash (widget +0x30, 0889BD24 of the id, 0x88b23d0.c:47-50) */
int port_options_is_speed_slider(uint32_t id_hash);

/* the toggle type id our TOGGLEBUTTON gets (the game's are 0..7, 9 = none: REA 0x88c8cb0.c:21,34-46) */
#define PORT_TOGGLE_CAMERA 0x50

/* which file a whole-file read is for; *lang = PORT_LANG_* for the string tables */
enum { PORT_FILE_OTHER = 0, PORT_FILE_NEWGAME_XML, PORT_FILE_STRINGS, PORT_FILE_GAMEOPTIONS_XML, PORT_FILE_EXTRAOPTIONS_XML };
enum { PORT_LANG_ENG = 0, PORT_LANG_FRE, PORT_LANG_GER, PORT_LANG_ITA, PORT_LANG_SPA, PORT_LANG_JAP, PORT_LANG_COUNT };
int port_options_file_kind(const char *path, int *lang);

/* extra bytes asked of the game's reader for the edits below */
#define PORT_XML_SLACK     4096u
#define PORT_STRINGS_SLACK 512u

/* one of the three option screens (kind = PORT_FILE_*_XML): out gets the new text; returns its length
 * (<= cap), 0 = an anchor was not found exactly once or the file is edited already (then use the input as it is).
 *   newgame.xml     : rows Subtitles / Camera / Noise filter / Brightness
 *   gameoptions.xml : EXTRA OPTIONS reachable before the game is completed (moved above ACCOLADES)
 *   extraoptions.xml: CAMERA and NOISE FILTER first and open; the other rows locked until completion */
size_t port_options_edit_xml(int kind, const char *in, size_t n, char *out, size_t cap);
/* the old name, newgame.xml only */
size_t port_options_edit_newgame(const char *in, size_t n, char *out, size_t cap);

/* Strings.<Lang> in place: our keys appended to the {hash, offset} table, our UTF-16 texts after the
 * last text. len = the file's length, cap = the buffer's. Returns the new length, 0 = not changed. */
size_t port_options_edit_strings(uint8_t *buf, size_t len, size_t cap, int lang);
/* the file's length from its own table (the end of the text at the largest offset); 0 = not a table.
 * at(off, n) returns a pointer to n readable bytes at offset off of the file, or NULL. */
size_t port_options_strings_length(const uint8_t *(*at)(void *ctx, size_t off, size_t n), void *ctx);

/* a widget tag's text (the XML parser's current tag): PORT_TOGGLE_CAMERA when its toggletype is ours, else -1 */
int port_options_toggle_type(const char *tag);

#endif
