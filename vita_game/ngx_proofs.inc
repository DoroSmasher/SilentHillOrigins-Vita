/* quiet (Fable, 2026-11-03): proof verdicts kept across launches.
 *
 * fab51 proved its variants again at every launch: six scene crop proofs of
 * 133-167 ms in the first ~300 frames, and C1 / W2 waited for four exact
 * kind-1 replays of the gpu3 harness (0.3-0.9 s stalls, one per 20 s). The
 * verdicts are now kept in ux0:data/sho_native/proofs.txt, one line:
 *   key=<build> c1=<v> w2=<v> crop1=<v> crop2=<v> fogc1=<v> half4=<v>   (fog2: + the one-pass fog composite, the 128x80 HALF4 fog mask)
 * v: 1 proven, -1 failed, 0 no verdict. The key is the build's release
 * (SHO_GAME_VERSION, e.g. 02.20-fab52) and the renderer's compile time: any
 * renderer rebuild proves again. Same key: a proven variant starts with its
 * proof counters at the threshold (shown at once, no new proofs), a failed one
 * with a failure (off, as after a failure now). Other key: the file is
 * ignored and everything is proven as before. A verdict that changes is
 * written at once; a failure for a key stays (a later pass does not undo it).
 * diag.txt "1": the file is not applied (every proof runs as in fab51), new
 * verdicts are still written. The forcing files (gpu3_c1.txt, w2_order.txt,
 * scene_crop.txt) work as before over this.
 *
 * Log: PROOFS LOAD once (the file's values, match, applied), PROOFS SAVE per
 * write. */
#ifndef SHO_GAME_VERSION
#define SHO_GAME_VERSION "unknown"
#endif
#define NGX_PF_PATH "ux0:data/sho_native/proofs.txt"
static int ngx_pf_loaded, ngx_pf_match, ngx_pf_applied;
static int ngx_pf_saved[6];   /* what the file holds for this key (c1, w2, crop1, crop2, fogc1, half4) */
static char ngx_pf_key[96];
static int ngx_pf_status(int v){
    switch (v) {
    case 0: return ngx_c1_fail || ngx_c1_v0_fail ? -1 : ngx_c1_proven ? 1 : 0;
    case 1: return ngx_w2_fail || ngx_w2_v0_fail ? -1 : ngx_w2_proven ? 1 : 0;
    case 4: return ngx_fogc1_fail ? -1 : ngx_fogc1_proven;   /* fog2 FOGC1 (ngx_fx_cheap.inc): the proven alpha mode 1-3 */
    case 5: return ngx_vfog_h4_fail ? -1 : ngx_vfog_h4_proven ? 1 : 0;   /* fog2 HALF4 (ngx_vfog_pass.inc) */
    default: { const int m = v - 1; return ngx_sc_fail[m] ? -1 : ngx_sc_pass[m] >= NGX_SC_PROOFS ? 1 : 0; }
    }
}
static int ngx_pf_clamp(int x){ return x > 0 ? 1 : x < 0 ? -1 : 0; }
static void ngx_pf_load(void){
    if (ngx_pf_loaded) return;
    ngx_pf_loaded = 1;
    snprintf(ngx_pf_key, sizeof ngx_pf_key, "%s@%s_%s", SHO_GAME_VERSION, __DATE__, __TIME__);
    for (char *c = ngx_pf_key; *c; c++) if (*c == ' ' || *c == '=') *c = '_';
    char fk[128] = "-"; int v[6] = { 0, 0, 0, 0, 0, 0 }, got = -1, had = 0;
    FILE *f = fopen(NGX_PF_PATH, "r");
    if (f) { had = 1; got = fscanf(f, "key=%127s c1=%d w2=%d crop1=%d crop2=%d fogc1=%d half4=%d", fk, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]); fclose(f); }
    for (int i = 0; i < 6; i++) v[i] = i == 4 ? (v[i] < 0 ? -1 : v[i] > 3 ? 0 : v[i]) : ngx_pf_clamp(v[i]);
    ngx_pf_match = got == 7 && !strcmp(fk, ngx_pf_key);
    ngx_pf_applied = ngx_pf_match && !ngx_diag_on();
    for (int i = 0; i < 6; i++) ngx_pf_saved[i] = ngx_pf_match ? v[i] : 0;
    if (ngx_pf_applied) {
        if (v[0] < 0 && !ngx_c1_fail) ngx_c1_fail = 1;
        if (v[0] > 0) { if (ngx_c1_v0_pass < 4) ngx_c1_v0_pass = 4; if (ngx_c1_pass < 4) ngx_c1_pass = 4; }
        ngx_c1_proven = ngx_c1_v0_pass >= 4 && ngx_c1_pass >= 4 && !ngx_c1_v0_fail && !ngx_c1_fail;   /* ngx_g3_c1_update's rule */
        if (v[1] < 0 && !ngx_w2_fail) ngx_w2_fail = 1;
        if (v[1] > 0 && ngx_w2_pass < 4) ngx_w2_pass = 4;
        ngx_w2_proven = ngx_w2_pass >= 4 && !ngx_w2_fail && !ngx_w2_v0_fail;                        /* ngx_w2_update's rule */
        for (int m = 1; m <= 2; m++) {
            if (v[1 + m] < 0 && !ngx_sc_fail[m]) ngx_sc_fail[m] = 1;
            if (v[1 + m] > 0 && ngx_sc_pass[m] < NGX_SC_PROOFS) ngx_sc_pass[m] = NGX_SC_PROOFS;
        }
    }
    if (ngx_pf_applied) {   /* fog2 FOGC1 */
        if (v[4] < 0 && !ngx_fogc1_fail) ngx_fogc1_fail = 1;
        if (v[4] > 0) { if (ngx_fogc1_passm[v[4]] < 4) ngx_fogc1_passm[v[4]] = 4; if (ngx_fogc1_pass < 4) ngx_fogc1_pass = 4; }
        ngx_fogc1_proven = v[4] > 0 && !ngx_fogc1_fail ? v[4] : 0;
        if (v[5] < 0 && !ngx_vfog_h4_fail) ngx_vfog_h4_fail = 1;   /* fog2 HALF4 */
        if (v[5] > 0 && ngx_vfog_h4_pass < 4) ngx_vfog_h4_pass = 4;
        ngx_vfog_h4_proven = ngx_vfog_h4_pass >= 4 && !ngx_vfog_h4_fail;
    }
    fprintf(stderr, "PROOFS LOAD key=%s c1=%d w2=%d crop1=%d crop2=%d fogc1=%d half4=%d file=%s file_key=%s match=%d applied=%d diag=%d\n",
            ngx_pf_key, v[0], v[1], v[2], v[3], v[4], v[5], had ? (got == 7 ? "ok" : "unreadable") : "absent", fk, ngx_pf_match, ngx_pf_applied, ngx_diag_on());
}
/* after a verdict: the file, when what it says for this key changes */
static void ngx_pf_note(void){
    ngx_pf_load();
    int cur[6], ch = 0;
    for (int i = 0; i < 6; i++) {
        const int s = ngx_pf_status(i);
        cur[i] = ngx_pf_saved[i] < 0 ? -1 : s ? s : ngx_pf_saved[i];   /* a failure stays; no verdict keeps the file's */
        ch |= cur[i] != ngx_pf_saved[i];
    }
    if (!ch) return;
    FILE *f = fopen(NGX_PF_PATH, "w");
    int ok = 0;
    if (f) { ok = fprintf(f, "key=%s c1=%d w2=%d crop1=%d crop2=%d fogc1=%d half4=%d\n", ngx_pf_key, cur[0], cur[1], cur[2], cur[3], cur[4], cur[5]) > 0; ok &= fclose(f) == 0; }
    for (int i = 0; i < 6; i++) ngx_pf_saved[i] = cur[i];
    fprintf(stderr, "PROOFS SAVE key=%s c1=%d w2=%d crop1=%d crop2=%d fogc1=%d half4=%d ok=%d frame=%llu\n",
            ngx_pf_key, cur[0], cur[1], cur[2], cur[3], cur[4], cur[5], ok, (unsigned long long)ngx_stat[7]);
}
/* the gpu3 harness (quiet mode): C1 or W2, in their proof mode, without a verdict */
static int ngx_pf_open(void){
    ngx_pf_load(); ngx_g3_config();
    return (ngx_c1_cfg == -1 && ngx_pf_status(0) == 0) || (ngx_w2_cfg == -1 && ngx_pf_status(1) == 0);
}
