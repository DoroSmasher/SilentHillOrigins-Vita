/* builder (2026-11-25): the debug menu's tables, as the menu's code sees them. The tables themselves (debug_data.c,
 * made by prepare_sources.py from extract_debug_zones.py's output, i.e. from the player's image) are built on the
 * player's PC; the menu's code (debug-port.inc, debug.c, auto_run.inc) ships prebuilt. */
#ifndef SHO_DEBUG_DATA_TYPE_H
#define SHO_DEBUG_DATA_TYPE_H
typedef struct {const char *name;int value;} debug_flag;
typedef struct {const char *group,*label,*zone,*filter;unsigned first,count;} debug_zone;
extern const debug_flag debug_flags[];
extern const debug_zone debug_zones[];
extern const char *const debug_story_keys[];
extern const unsigned sho_debug_zone_count, sho_debug_story_key_count;
#define DEBUG_ZONE_COUNT sho_debug_zone_count
#define DEBUG_STORY_KEY_COUNT sho_debug_story_key_count
#endif
