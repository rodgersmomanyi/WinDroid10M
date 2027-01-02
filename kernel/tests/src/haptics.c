// The phone's vibration motor, as Windows' programs use it (nt/haptics.cpp): found by the class of its interface, and one
// request of 48 bytes that turns it on or off.
//   haptics.exe         what the device answers, and what the registry has for the shell
//   haptics.exe show    vibrates in several ways, for a display that writes down what it is told (tests/haptics.py)
//   haptics.exe set     what a user or another image could have in the registry: two values are 0, one is missing
//   haptics.exe on      starts it and waits to be killed; "off": starts it, stops it after a while and ends
// link: kernelbase.dll cfgmgr32.dll combase.dll ntdll.dll
#include "test.h"

IMPORT void Sleep(u32);
IMPORT int CloseHandle(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 CM_Get_Device_Interface_ListW(const GUID*, const u16*, u16*, u32, u32);
IMPORT u32 RegOpenKeyExW(HANDLE, const u16*, u32, u32, HANDLE*);
IMPORT u32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT u32 RegDeleteValueW(HANDLE, const u16*);
IMPORT u32 RegQueryValueExW(HANDLE, const u16*, u32*, u32*, void*, u32*);
IMPORT i32 NtShutdownSystem(u32);
IMPORT i32 RoInitialize(i32);
IMPORT i32 WindowsCreateString(const u16*, u32, HANDLE*);
IMPORT i32 RoGetActivationFactory(HANDLE, const GUID*, void**);

static const GUID kMotor = {0x825e8fd3, 0x6467, 0x4a5b, {0xab, 0xfb, 0xbb, 0x01, 0x07, 0x34, 0xff, 0x4d}};
static u16 g_path[256];

typedef struct { u32 size, one, another, zero, two, strength, zeros[5], on; } Request;

static HANDLE motor(void) {
    CM_Get_Device_Interface_ListW(&kMotor, 0, g_path, 256, 0);
    return CreateFileW(g_path, 0xC0000000, 3, 0, 3, 0, 0);
}
static u32 ask(HANDLE h, u32 code, Request r, u32 size) {
    u32 done = 0;
    return DeviceIoControl(h, code, &r, size, 0, 0, &done, 0) ? 0 : GetLastError();
}
static u32 turn(HANDLE h, u32 strength, u32 on) { return ask(h, 0x228000, (Request){48, 1, 1, 0, 2, strength, {0}, on}, 48); }

static HANDLE buttons(u32 rights) {
    HANDLE key = 0;
    const u32 e = RegOpenKeyExW((HANDLE)(i64)(i32)0x80000002, u"SYSTEM\\TOUCH\\BUTTONS", 0, rights, &key);
    if (e) say("  no key: %d\n", e);
    return key;
}
static void value(HANDLE key, const u16* name) {
    u32 v = 0, size = 4, type = 0;
    say("  %S: %d", name, RegQueryValueExW(key, name, 0, &type, &v, &size));
    say(", type %d, %d\n", type, v);
}

static HANDLE another(u16 how) {
    u16 line[] = u"C:\\t\\haptics.exe o?";
    line[18] = how;
    u64 startup[13] = {0};
    struct { HANDLE process, thread; u32 pid, tid; } p = {0};
    *(u32*)startup = sizeof startup;
    if (!CreateProcessW(0, line, 0, 0, 0, 0, 0, 0, startup, &p)) say("no process: error %d\n", GetLastError());
    return p.process;
}

// Windows.Phone.Devices.Notification.VibrationDevice, with which apps vibrate. It keeps the time itself.
typedef struct { void* unused[6]; i32 (*get)(void*, void**); } Statics;
typedef struct { void* unused[6]; i32 (*vibrate)(void*, i64); i32 (*cancel)(void*); } Device;
static i32 as_an_app(void) {
    static const GUID kStatics = {0x332fd2f1, 0x1c69, 0x4c91, {0x94, 0x9e, 0x4b, 0xb6, 0x7a, 0x85, 0xbd, 0xc7}};
    static const u16 kName[] = u"Windows.Phone.Devices.Notification.VibrationDevice";
    HANDLE name = 0;
    Statics** statics = 0;
    Device** device = 0;
    RoInitialize(1);
    WindowsCreateString(kName, sizeof kName / 2 - 1, &name);
    i32 e = RoGetActivationFactory(name, &kStatics, (void**)&statics);
    if (!e) e = (*statics)->get(statics, (void**)&device);
    if (e || !device) return e ? e : -1;
    e = (*device)->vibrate(device, 1000 * 10000);
    Sleep(1500);
    if (!e) e = (*device)->vibrate(device, 5000 * 10000);
    Sleep(500);
    if (!e) e = (*device)->cancel(device);
    return e;
}

// How long each takes, in half seconds, is what tests/haptics.py prints.
static void show(void) {
    HANDLE h = motor(), second = motor();
    turn(h, 80, 1), Sleep(1000), turn(h, 80, 0), Sleep(300);
    turn(h, 81, 1), turn(h, 81, 0), Sleep(300);  // at once: neither gets lost
    turn(h, 500, 1), Sleep(500), CloseHandle(h), Sleep(300);  // 100 is the most, and it ends with the handle,
    h = motor();
    turn(h, 40, 1), Sleep(500), turn(second, 41, 1), Sleep(500), CloseHandle(h), Sleep(500);  // but not with one that it was not started with,
    turn(second, 0, 1), Sleep(300);
    HANDLE child = another('n');  // 60; and with the process
    Sleep(1500), TerminateProcess(child, 0), Sleep(300);
    child = another('f');  // 70: started before the next, so its end is not the end of that
    Sleep(700), turn(second, 50, 1), WaitForSingleObject(child, 10000), Sleep(1000), turn(second, 50, 0), Sleep(300);
    for (u32 i = 0; i < 20000; ++i) turn(second, 90, ~i & 1);
    Sleep(300);
    if (as_an_app()) turn(second, 98, 1);  // which nobody expects
    Sleep(300), NtShutdownSystem(2);
}

void start(void) {
    const u16* line = GetCommandLineW();
    u32 n = 0;
    while (line[n]) ++n;
    if (line[n - 1] == 'w') show(), ExitProcess(0);
    if (line[n - 1] == 't') {
        const u32 none = 0;
        HANDLE key = buttons(0x20006);
        ExitProcess(RegSetValueExW(key, u"Vibrate", 0, 4, &none, 4) | RegSetValueExW(key, u"Intensity", 0, 4, &none, 4) | RegDeleteValueW(key, u"Duration"));
    }
    if (line[n - 1] == 'n') turn(motor(), 60, 1), Sleep(30000), ExitProcess(0);
    if (line[n - 1] == 'f') {
        HANDLE h = motor();
        turn(h, 70, 1), Sleep(1200), turn(h, 70, 0), ExitProcess(0);
    }
    HANDLE h = motor();
    say("found: %S\n", g_path);
    say("opened: %s\n", h != (HANDLE)-1 ? "yes" : "no");
    say("on %d, ", turn(h, 80, 1));
    say("off %d, ", turn(h, 80, 0));
    say("off again %d\n", turn(h, 80, 0));
    const Request on = {48, 1, 1, 0, 2, 80, {0}, 1}, other = {48, 1, 1, 0, 3, 80, {0}, 1}, longer = {48, 1, 1, 0, 2, 80, {0}, 300};
    say("too short: %d, ", ask(h, 0x228000, on, 44));
    say("another request: %d, ", ask(h, 0x228004, on, 48));
    say("another kind: %d, ", ask(h, 0x228000, other, 48));
    say("neither on nor off: %d, ", ask(h, 0x228000, longer, 48));
    u32 done = 0;
    say("no memory: %d\n", DeviceIoControl(h, 0x228000, (void*)0x10, 48, 0, 0, &done, 0) ? 0 : GetLastError());
    say("for the shell\n");
    HANDLE key = buttons(0x20019);
    value(key, u"Vibrate"), value(key, u"Intensity"), value(key, u"Duration");
    ExitProcess(0);
}
