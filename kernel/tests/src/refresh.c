// The display's refresh rate (POCKETNT_REFRESH_RATE): everyone who can be asked says the same one, the vertical blank comes as
// often as that, and the scan line is at the top when it has come.
// GetDC is minuser.dll's, which connects the process to win32k when it is loaded; without that there are no GDI handles.
// link: kernelbase.dll win32u.dll minuser.dll
#include "test.h"

typedef struct { u32 adapter, luid[2], sources, precise; } Adapter;
typedef struct { u32 count; Adapter* list; } Adapters;
typedef struct { u32 adapter, source; void* modes; u32 count; } ModeList;
typedef struct { u32 adapter, device, source; } WaitVBlank;
typedef struct { u32 adapter, source; u8 in_blank; u32 line; } ScanLine;

IMPORT int QueryPerformanceCounter(u64*);
IMPORT int QueryPerformanceFrequency(u64*);
IMPORT HANDLE GetDC(HANDLE);
IMPORT i32 NtGdiGetDeviceCaps(HANDLE, i32);
IMPORT i32 NtUserEnumDisplaySettings(void*, u32, void*, u32);
IMPORT u32 NtGdiDdDDIEnumAdapters2(Adapters*);
IMPORT u32 NtGdiDdDDIGetDisplayModeList(ModeList*);
IMPORT u32 NtGdiDdDDIWaitForVerticalBlankEvent(WaitVBlank*);
IMPORT u32 NtGdiDdDDIGetScanLine(ScanLine*);
IMPORT u32 NtUserQueryDisplayConfig(u32, u32*, void*, u32*, void*, u32*, u64);
IMPORT u32 NtUserDisplayConfigGetDeviceInfo(void*);

_Static_assert(__builtin_offsetof(ModeList, modes) == 8 && __builtin_offsetof(ModeList, count) == 0x10, "ModeList layout");
_Static_assert(__builtin_offsetof(ScanLine, in_blank) == 8 && __builtin_offsetof(ScanLine, line) == 0xC, "ScanLine layout");

static u32 info[0x7F0 / 4];

void start(void) {
    HANDLE dc = GetDC(0);
    say("caps: %d\n", NtGdiGetDeviceCaps(dc, 116));  // VREFRESH

    u8 dm[0xDC];
    memset(dm, 0, sizeof dm);
    *(u16*)(dm + 0x44) = sizeof dm;  // dmSize
    i32 es = NtUserEnumDisplaySettings(0, (u32)-1, dm, 0);
    say("settings: %d (status %x)\n", (i32)*(u32*)(dm + 0xB8), (u32)es);

    Adapter adapters[4];
    Adapters a = {4, adapters};
    u32 s = NtGdiDdDDIEnumAdapters2(&a);
    if (s || a.count == 0) {
        say("adapters failed: %x (%d)\n", s, (i32)a.count);
        ExitProcess(1);
    }

    u32 mode[11];
    memset(mode, 0, sizeof mode);
    ModeList ml = {adapters[0].adapter, 0, mode, 1};
    s = NtGdiDdDDIGetDisplayModeList(&ml);
    say("mode: %d (%d/%d, status %x)\n", (i32)mode[3], (i32)mode[4], (i32)mode[5], s);

    u32 path[18];
    u32 qmodes[32];
    memset(path, 0, sizeof path);
    memset(qmodes, 0, sizeof qmodes);
    u32 np = 1, nm = 2;
    s = NtUserQueryDisplayConfig(2 /* QDC_ONLY_ACTIVE_PATHS */, &np, path, &nm, qmodes, 0, 0);
    say("config: path %d/%d, signal %d/%d (status %x)\n", (i32)path[12], (i32)path[13], (i32)qmodes[24], (i32)qmodes[25], s);

    // What dxgi.dll and the window manager ask instead: DISPLAYCONFIG_GET_DISPLAY_INFO, source 0.
    info[0] = (u32)-2, info[1] = sizeof info, info[2] = adapters[0].luid[0], info[3] = adapters[0].luid[1];
    s = NtUserDisplayConfigGetDeviceInfo(info);
    say("device info: %d/%d (status %x)\n", (i32)info[0x790 / 4], (i32)info[0x794 / 4], s);

    // The time from one blank to the next, as most of them have it: on a busy machine some come late.
    enum { kBlanks = 32 };
    WaitVBlank vb = {adapters[0].adapter, 0, 0};
    u64 second, last = 0, apart[kBlanks];
    u32 n = 0, top = 0;
    QueryPerformanceFrequency(&second);
    for (u32 i = 0; i <= kBlanks && !s; ++i) {
        s = NtGdiDdDDIWaitForVerticalBlankEvent(&vb);
        u64 now;
        QueryPerformanceCounter(&now);
        ScanLine at = {adapters[0].adapter, 0, 0, 0};
        if (!s) s = NtGdiDdDDIGetScanLine(&at);
        if (at.in_blank || at.line < *(u32*)(dm + 0xB0) / 4) ++top;
        if (i) {
            u32 k = n++;
            for (; k && apart[k - 1] > now - last; --k) apart[k] = apart[k - 1];
            apart[k] = now - last;
        }
        last = now;
    }
    const u64 middle = n ? apart[n / 2] : 0;
    say("vblank: %d a second (status %x)\n", middle ? (i32)((second * 10 / middle + 50) / 100 * 10) : 0, s);
    // Not each time, for the same reason. With clocks that do not agree it would be never, or by chance always.
    say("scan line: %s\n", top > kBlanks / 4 ? "at the top after a blank" : "NOT AT THE TOP AFTER A BLANK");
    ExitProcess(0);
}
