/* vrw60: the coverage run's journal (a long play through the whole game), included by
 * vrw_game_room.inc (its game_debug_location; this file's cov_tick runs at every draw buffer the
 * game sets, vrw_game_draw_buffer). DIAGNOSTIC, read only.
 *
 * Per location (the zone name of game_debug_location, checked every 30 shown frames):
 *  - "VRW COV enter" / "VRW COV leave" with the shown frame, so every 300-frame report of the
 *    driver (DRAW, PROJ, MFX, PTX, SHADOW, MATFX, FLASH, ROOM, POSTFX, FOG...) can be cut by zone;
 *  - the old path's callers of that stay (ngu_vrw_callers_flush, tag "zone:<name>"): what the game
 *    still draws or clears past the driver there;
 *  - the GE clears (0897ECBC, vrw_game_gu_clear) and the PSP lamp shadow copies (088EBB54,
 *    vrw_game_lamp_readback) of that stay, by caller: a caller not known today shows here;
 *  - screen shots into ux0:data/sho_native/cov/: 1.5 s after entering, then every 20 s in the same
 *    zone; 300 at most (~117 MB). */
#define COV_SHOTS_MAX 300u
#define COV_CLEAR_CALLERS 8u
static struct { char zone[48]; uint64_t entered, next_shot, last_check; unsigned visits, shots; int dir; } COV;
static struct { uint32_t ra, n; } cov_clears[COV_CLEAR_CALLERS];
static uint32_t cov_clears_other, cov_readbacks;
void ngu_vrw_callers_flush(const char *tag);
int sceIoMkdir(const char *path, int mode);

static void cov_clear_flush(void){
    fprintf(stderr, "VRW COV clears");
    for (unsigned i = 0; i < COV_CLEAR_CALLERS && cov_clears[i].ra; i++) fprintf(stderr, " %08X=%u", (unsigned)cov_clears[i].ra, (unsigned)cov_clears[i].n);
    fprintf(stderr, " other=%u lamp_readbacks=%u\n", (unsigned)cov_clears_other, (unsigned)cov_readbacks);
    memset(cov_clears, 0, sizeof cov_clears); cov_clears_other = 0; cov_readbacks = 0;
}
/* 0897ECBC(flags): counted by its caller; nothing drawn (prepare_vrw.py TABLE) */
int vrw_game_gu_clear(uint32_t flags, uint32_t ra){
    (void)flags;
    for (unsigned i = 0; i < COV_CLEAR_CALLERS; i++)
        if (cov_clears[i].ra == ra || !cov_clears[i].ra) { cov_clears[i].ra = ra; cov_clears[i].n++; return 0; }
    cov_clears_other++;
    return 0;
}
/* 088EBB54: the PSP lamp shadow map copied into RAM; not done, counted */
int vrw_game_lamp_readback(void){ cov_readbacks++; return 0; }

static __attribute__((unused)) void cov_shot(uint64_t f){
    if (COV.shots >= COV_SHOTS_MAX) return;
    if (!COV.dir) { (void)sceIoMkdir("ux0:data/sho_native/cov", 0777); COV.dir = 1; }
    char path[160];
    snprintf(path, sizeof path, "ux0:data/sho_native/cov/s%03u_f%07llu_%s.bmp", COV.shots, (unsigned long long)f, COV.zone[0] ? COV.zone : "none");
    if (vrw_screen_shot(path)) { COV.shots++; fprintf(stderr, "VRW COV shot %s\n", path); }
}
static void cov_tick(void){
    const uint64_t f = vrw_frames_shown();
    if (f == COV.last_check) return;
    /* vrw64: no screen shots any more (each one stalled the game ~0.2 s: the coverage run is over) */
    if (f - COV.last_check < 30u) return;
    COV.last_check = f;
    char loc[96]; game_debug_location(loc, sizeof loc);
    char zone[48]; unsigned k = 0;
    for (const char *c = loc; *c && *c != ' ' && k < sizeof zone - 1u; c++) zone[k++] = *c;
    zone[k] = 0;
    if (!strcmp(zone, COV.zone)) return;
    if (COV.zone[0] || COV.entered) {
        fprintf(stderr, "VRW COV leave zone=%s frame=%llu frames=%llu\n", COV.zone[0] ? COV.zone : "none", (unsigned long long)f,
                (unsigned long long)(f - COV.entered));
        char tag[80]; snprintf(tag, sizeof tag, "zone:%s", COV.zone[0] ? COV.zone : "none");
        ngu_vrw_callers_flush(tag);
        cov_clear_flush();
    }
    if (COV.zone[0] && zone[0]) vrw_level_changed();   /* vrw231 (B39): not diagnostic: the driver frees its effect targets */
    memcpy(COV.zone, zone, sizeof zone); COV.entered = f; COV.visits++;
    fprintf(stderr, "VRW COV enter zone=%s frame=%llu visit=%u where=%s\n", zone[0] ? zone : "none", (unsigned long long)f, COV.visits, loc[0] ? loc : "?");
    COV.next_shot = zone[0] ? f + 90u : 0u;
}
