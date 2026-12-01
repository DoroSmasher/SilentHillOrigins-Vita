#ifndef SHO_FRAME_DIAG_WAITS_H
#define SHO_FRAME_DIAG_WAITS_H
#include "frame_diag.h"
#if SHO_FRAME_DIAG && defined(__vita__)
/* Declare the SDK APIs before defining wrappers. Each argument is evaluated
 * exactly once; the original call, timeout and ownership are unchanged. */
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/display.h>
#include <psp2/audioout.h>
#define sceKernelWaitSema(...) FRAME_DIAG_CALL("sceKernelWaitSema",sceKernelWaitSema(__VA_ARGS__))
#define sceKernelWaitEventFlag(...) FRAME_DIAG_CALL("sceKernelWaitEventFlag",sceKernelWaitEventFlag(__VA_ARGS__))
#define sceKernelWaitThreadEnd(...) FRAME_DIAG_CALL("sceKernelWaitThreadEnd",sceKernelWaitThreadEnd(__VA_ARGS__))
#define sceKernelDelayThread(...) FRAME_DIAG_CALL("sceKernelDelayThread",sceKernelDelayThread(__VA_ARGS__))
#define sceKernelDelayThreadCB(...) FRAME_DIAG_CALL("sceKernelDelayThreadCB",sceKernelDelayThreadCB(__VA_ARGS__))
#define sceDisplayWaitVblankStart(...) FRAME_DIAG_CALL("sceDisplayWaitVblankStart",sceDisplayWaitVblankStart(__VA_ARGS__))
#define sceDisplaySetFrameBuf(...) FRAME_DIAG_CALL("sceDisplaySetFrameBuf",sceDisplaySetFrameBuf(__VA_ARGS__))
#define sceAudioOutOutput(...) FRAME_DIAG_CALL("sceAudioOutOutput",sceAudioOutOutput(__VA_ARGS__))
#endif
#endif
