/* Game-specific bring-up additions. All unsupported functions still stop. */
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include <stdio.h>
#include <string.h>

/* Preserve newer runtime handlers; add only missing game requirements. */
static void register_if_missing(uint32_t nid,const char *lib,const char *name,psp_hle_fn fn) {
 int count; const psp_hle_entry *entries=psp_hle_entries(&count);
 for(int i=0;i<count;++i)if(entries[i].nid==nid)return;
 psp_hle_register(nid,lib,name,fn);
}
static uint32_t umd_callback;
static uint32_t power_callbacks[16];
static uint32_t umd_state = 0x12u;
static int volatile_locked;
static uint32_t cpu_clock = 222, bus_clock = 111, pll_clock = 222;
static uint32_t edram_translation;
static uint32_t av_module_loaded;
static uint32_t savedata_params;
static int savedata_status;
static void savedata_init(void) {
    uint32_t p=psp_arg(0);
    if(!psp_mem_ptr(p,128) || psp_read32(p)<128) { psp_ret(0x80110303u); return; }
    if(savedata_status) { psp_ret(0x80110001u); return; }
    savedata_params=p; savedata_status=1;
    fprintf(stderr,"SAVEDATA init mode=%u size=%u game=%.13s save=%.20s\n",
        psp_read32(p+48),psp_read32(p),(char*)psp_mem_ptr(p+60,13),(char*)psp_mem_ptr(p+76,20));
    psp_ret(0);
}
static void savedata_get_status(void) {
    psp_ret(savedata_status);
    if(savedata_status==1) savedata_status=2;
    else if(savedata_status==4) savedata_status=0;
}
static void savedata_update(void) {
    if(savedata_status!=2) { psp_ret(0x80110002u); return; }
    uint32_t mode=psp_read32(savedata_params+48),result;
    /* This bring-up memory stick has no saves. Implement only the actual
     * missing-file result; saving and encrypted reads remain explicit stops. */
    if(mode==0 || mode==2 || mode==4) result=0x80110307u;
    else if(mode==15 || mode==16) result=0x80110327u;
    else if(mode==11 && psp_read32(savedata_params)>=1536) {
        uint32_t list=psp_read32(savedata_params+1524);
        if(!psp_mem_ptr(list,12)) { psp_ret(0x80110328u); return; }
        psp_write32(list+4,0); result=0;
    }
    else {
        extern void psp_unimplemented(uint32_t,const char*);
        psp_unimplemented(psp_trace_last(),"savedata mode not implemented"); return;
    }
    psp_write32(savedata_params+28,result); savedata_status=3; psp_ret(0);
}
static void savedata_shutdown(void) {
    if(savedata_status!=3) { psp_ret(0x80110002u); return; }
    savedata_status=4; psp_ret(0);
}
static uint32_t system_language = 1, confirm_button = 1;
static void impose_set_language(void) {
    system_language = psp_arg(0); confirm_button = psp_arg(1); psp_ret(0);
}
static void impose_get_language(void) {
    if (psp_arg(0)) psp_write32(psp_arg(0), system_language);
    if (psp_arg(1)) psp_write32(psp_arg(1), confirm_button);
    psp_ret(0);
}
static void umd_register_callback(void) {
    if (!psp_threadman_callback_exists(psp_arg(0))) { psp_ret(0x800201A8u); return; }
    umd_callback = psp_arg(0);
    fprintf(stderr, "UMD register callback uid=0x%08X\n", umd_callback);
    psp_ret(0);
}
static void power_register_callback(void) {
    int32_t slot = (int32_t)psp_arg(0);
    if (!psp_threadman_callback_exists(psp_arg(1))) { psp_ret(0x800201A8u); return; }
    if (slot == -1) for (slot = 0; slot < 16 && power_callbacks[slot]; ++slot) {}
    if (slot < 0 || slot >= 16) { psp_ret(0x80000003u); return; }
    power_callbacks[slot] = psp_arg(1);
    psp_threadman_notify_callback(psp_arg(1), 0x1080u);
    fprintf(stderr, "POWER register callback uid=%08X slot=%d\n", psp_arg(1), slot);
    psp_ret((uint32_t)slot);
}
static void device_control(void) {
    char name[128]; psp_str(psp_arg(0), name, sizeof name);
    uint32_t command = psp_arg(1), arg = psp_arg(2), arglen = psp_arg(3);
    uint32_t output = psp_arg(4), outlen = psp_arg(5);
    fprintf(stderr, "DEVCTL %s cmd=%08X in=%08X/%u out=%08X/%u\n", name, command, arg, arglen, output, outlen);
    if (!strcmp(name, "fatms0:") && command == 0x02415821 && arglen >= 4 && psp_mem_ptr(arg, 4)) {
        uint32_t uid = psp_read32(arg);
        if (psp_threadman_notify_callback(uid, 1)) { psp_ret(0x80010016u); return; }
        psp_ret(0); return;
    }
    if ((!strcmp(name, "ms0:") || !strcmp(name, "fatms0:")) && command == 0x02425818 &&
        arglen >= 4 && psp_mem_ptr(arg, 4)) {
        uint32_t destination = psp_read32(arg);
        if (!psp_mem_ptr(destination, 20)) { psp_ret(0x80010016u); return; }
        /* Virtual 2 GiB memory stick: 32 KiB clusters, 512-byte sectors. */
        psp_write32(destination, 65536); psp_write32(destination + 4, 65536);
        psp_write32(destination + 8, 65536); psp_write32(destination + 12, 512);
        psp_write32(destination + 16, 64); psp_ret(0); return;
    }
    fprintf(stderr, "STOP device_control_unimplemented\n"); fflush(stderr);
    /* Preserve a hard stop for commands whose semantics are not implemented. */
    extern void psp_unimplemented(uint32_t, const char *);
    psp_unimplemented(psp_trace_last(), "sceIoDevctl command");
}
static void umd_check_medium(void) { psp_ret(1); }
static void umd_get_state(void) { psp_ret(umd_state); }
/* The mounted image never changes state asynchronously, so there are no
 * pending drive waits to cancel in this host backend. */
static void umd_cancel_wait(void) { psp_ret(0); }
static void umd_error_state(void) { psp_ret(0); }
static void umd_wait_state(void) { psp_ret((umd_state & psp_arg(0)) ? 0 : SCE_KERNEL_ERROR_WAIT_TIMEOUT); }
static void umd_activate(void) {
    char drive[32]; psp_str(psp_arg(1), drive, sizeof drive);
    if (psp_arg(0) != 1 || strcmp(drive, "disc0:")) { psp_ret(0x80010016u); return; }
    umd_state = 0x32u;
    if (umd_callback) psp_threadman_notify_callback(umd_callback, umd_state);
    psp_ret(0);
}
static void umd_deactivate(void) { umd_state = 0x12u; psp_ret(0); }
static void load_module(void) {
    char path[512]; psp_str(psp_arg(0), path, sizeof path);
    if (strcmp(path, "disc0:/PSP_GAME/USRDIR/MODULES/LIBFONT.PRX")) {
        fprintf(stderr, "MODULE unsupported path=%s\n", path);
        extern void psp_unimplemented(uint32_t, const char *);
        psp_unimplemented(psp_trace_last(), "module without an AOT or HLE implementation"); return;
    }
    uint64_t bytes=0;int directory=0;
    if (psp_io_path_info(path,&bytes,&directory) || directory || !bytes) {
        static unsigned reported;
        if(!reported++)fprintf(stderr,"MODULE missing guest path=%s\n",path);
        psp_ret(0x80010002u); return;
    }
    fprintf(stderr, "MODULE mapped to HLE: %s bytes=%llu uid=00060000\n", path,(unsigned long long)bytes);
    psp_ret(0x60000u);
}
static void start_module(void) {
    if (psp_arg(0) != 0x60000u) { psp_ret(0x8002012Eu); return; }
    if (psp_arg(3)) psp_write32(psp_arg(3), 0);
    psp_ret(0);
}
static void volatile_lock(void) {
    if (psp_arg(0)) { psp_ret(0x80010016u); return; }
    if (volatile_locked) { psp_ret(0x802B0200u); return; }
    if (psp_arg(1)) psp_write32(psp_arg(1), 0x08400000u);
    if (psp_arg(2)) psp_write32(psp_arg(2), 0x00400000u);
    volatile_locked = 1; psp_ret(0);
}
static void volatile_unlock(void) { volatile_locked = 0; psp_ret(0); }
static void set_clock(void) {
    uint32_t pll = psp_arg(0), cpu = psp_arg(1), bus = psp_arg(2);
    if (pll < 19 || pll > 333 || !cpu || cpu > pll || !bus || bus * 2 > pll) {
        psp_ret(0x80010016u); return;
    }
    pll_clock = pll; cpu_clock = cpu; bus_clock = bus;
    fprintf(stderr, "CLOCK guest pll=%u cpu=%u bus=%u (native host execution)\n", pll_clock, cpu_clock, bus_clock);
    psp_ret(0);
}
static void system_param_int(void) {
    uint32_t id = psp_arg(0), output = psp_arg(1), value;
    if (!psp_mem_ptr(output, 4)) { psp_ret(0x80010016u); return; }
    switch (id) {
    case 8: {   /* lang1: the Vita's language (vita_game/save_dialog_vita.c); English when it can not be read */
        extern int sho_vita_language_psp(void) __attribute__((weak));
        const int vl = sho_vita_language_psp ? sho_vita_language_psp() : -1;
        value = vl >= 0 ? (uint32_t)vl : system_language; break; }
    case 9: value = confirm_button; break;
    default:
        fprintf(stderr, "SYSTEM_PARAM unsupported id=%u\n", id);
        psp_ret(0x80110103u); return;
    }
    psp_write32(output, value); psp_ret(0);
}
static void edram_set_translation(void) {
    uint32_t value = psp_arg(0), old = edram_translation;
    if (value && (value < 512 || value > 4096 || (value & (value - 1)))) {
        psp_ret(0x80010016u); return;
    }
    edram_translation = value; psp_ret(old);
}
static void utility_load_module(void) {
    uint32_t id = psp_arg(0);
    if (id >= 0x300u && id <= 0x307u) {
        /* Library lifecycle only: every not-yet-implemented exported operation
         * remains guarded by a hard stop. This does not implement a decoder. */
        av_module_loaded |= 1u << (id - 0x300u);
        fprintf(stderr, "UTILITY AV library registered id=%08X (individual API guards remain)\n", id);
        psp_ret(0); return;
    }
    fprintf(stderr, "UTILITY module not implemented id=%08X\n", id);
    extern void psp_unimplemented(uint32_t, const char *);
    psp_unimplemented(psp_trace_last(), "sceUtilityLoadModule library");
}
static void utility_unload_module(void) {
    uint32_t id=psp_arg(0);
    if (id<0x300u || id>0x307u || !(av_module_loaded & (1u<<(id-0x300u)))) {
        psp_ret(0x80111103u); return;
    }
    av_module_loaded &= ~(1u<<(id-0x300u)); psp_ret(0);
}
static void origins_dmac_copy(void) {
    uint32_t n=psp_arg(2);
    static unsigned log;
    if(log++<8) fprintf(stderr,"DMAC %08X -> %08X n=%u\n",psp_arg(1),psp_arg(0),n);
    void *dest=psp_mem_ptr(psp_arg(0),n), *src=psp_mem_ptr(psp_arg(1),n);
    if(!dest || !src) { psp_ret(0x80010016u); return; }
    memmove(dest,src,n); psp_ret(0);
}
void origins_hle_register(void) {
    register_if_missing(0x50C4CD57,"sceUtility","sceUtilitySavedataInitStart",savedata_init);
    register_if_missing(0x8874DBE0,"sceUtility","sceUtilitySavedataGetStatus",savedata_get_status);
    register_if_missing(0xD4B95FFB,"sceUtility","sceUtilitySavedataUpdate",savedata_update);
    register_if_missing(0x9790B33C,"sceUtility","sceUtilitySavedataShutdownStart",savedata_shutdown);
    register_if_missing(0x617F3FE6,"sceDmac","sceDmacMemcpy",origins_dmac_copy);
    extern void origins_font_register(void);
    origins_font_register();
    extern void origins_movie_register(void);
    origins_movie_register();
    extern void origins_audio_register(void);
    origins_audio_register();
    register_if_missing(0x36AA6E91, "sceImpose", "sceImposeSetLanguageMode", impose_set_language);
    register_if_missing(0x24FD7BCF, "sceImpose", "sceImposeGetLanguageMode", impose_get_language);
    register_if_missing(0xAEE7404D, "sceUmdUser", "sceUmdRegisterUMDCallBack", umd_register_callback);
    register_if_missing(0x04B7766E, "scePower", "scePowerRegisterCallback", power_register_callback);
    register_if_missing(0x54F5FB11, "IoFileMgrForUser", "sceIoDevctl", device_control);
    register_if_missing(0x46EBB729, "sceUmdUser", "sceUmdCheckMedium", umd_check_medium);
    register_if_missing(0x6B4A146C, "sceUmdUser", "sceUmdGetDriveStat", umd_get_state);
    register_if_missing(0x6AF9B50A, "sceUmdUser", "sceUmdCancelWaitDriveStat", umd_cancel_wait);
    register_if_missing(0x20628E6F, "sceUmdUser", "sceUmdGetErrorStat", umd_error_state);
    register_if_missing(0x8EF08FCE, "sceUmdUser", "sceUmdWaitDriveStat", umd_wait_state);
    register_if_missing(0x4A9E5E29, "sceUmdUser", "sceUmdWaitDriveStatCB", umd_wait_state);
    register_if_missing(0xC6183D47, "sceUmdUser", "sceUmdActivate", umd_activate);
    register_if_missing(0xE83742BA, "sceUmdUser", "sceUmdDeactivate", umd_deactivate);
    register_if_missing(0x977DE386, "ModuleMgrForUser", "sceKernelLoadModule", load_module);
    register_if_missing(0x50F0C1EC, "ModuleMgrForUser", "sceKernelStartModule", start_module);
    register_if_missing(0x3E0271D3, "sceSuspendForUser", "sceKernelVolatileMemLock", volatile_lock);
    register_if_missing(0xA14F40B2, "sceSuspendForUser", "sceKernelVolatileMemTryLock", volatile_lock);
    register_if_missing(0xA569E425, "sceSuspendForUser", "sceKernelVolatileMemUnlock", volatile_unlock);
    register_if_missing(0x737486F2, "scePower", "scePowerSetClockFrequency", set_clock);
    /* Firmware 3.50 alias; its NID is not SHA1 of the canonical name.
     * Reference: PPSSPP Core/HLE/scePower.cpp scePower export table. */
    psp_hle_register_unnamed(0xEBD177D6, "scePower", set_clock);
    register_if_missing(0xA5DA2406, "sceUtility", "sceUtilityGetSystemParamInt", system_param_int);
    register_if_missing(0xB77905EA, "sceGe_user", "sceGeEdramSetAddrTranslation", edram_set_translation);
    register_if_missing(0x2A2B3DE0, "sceUtility", "sceUtilityLoadModule", utility_load_module);
    register_if_missing(0xE49BFE92, "sceUtility", "sceUtilityUnloadModule", utility_unload_module);
}
