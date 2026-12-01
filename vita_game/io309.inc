/* Claude 309 (appended to iofilemgr.c by build.py). */
/* Where a guest file's bytes live, for native code that reads them itself:
 * a disc path gives the image and the byte window inside it, any other path
 * the mapped host file from offset 0 (len 0: up to its end). 0 on success. */
int psp_io_locate(const char *guest, char *file, size_t cap, uint64_t *base, uint64_t *len) {
    iso_entry e;
    if (iso_lookup(guest, &e) == 0) {
        fclose(e.f);
        if (e.is_dir || e.is_device) return -1;
        snprintf(file, cap, "%s", g_umd_image);
        *base = e.base; *len = e.len;
        return 0;
    }
    if (!strncmp(guest, "disc0:", 6)) return -1;
    map_path(guest, file, cap);
    *base = 0; *len = 0;
    return 0;
}

