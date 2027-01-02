// The Wi-Fi adapter below Windows' own Wi-Fi service (src/nt/wifi.cpp), asked as wlanmsm.dll and pntwifi.dll do it. The
// lines are the app's: N is Android's network, W its Wi-Fi: {used, security, signal, frequency, name in hex}...
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT u32 GetLastError(void);
IMPORT void Sleep(u32);

static void line(const char* s) {
    HANDLE h = CreateFileW(L"C:\\t\\wifi.in", 4, 3, 0, 4, 0, 0);  // append
    u32 n = 0;
    while (s[n]) ++n;
    WriteFile(h, s, n, &n, 0);
    CloseHandle(h);
}

static void present(HANDLE android, const char* what) {  // waits until it is another one
    struct { u32 security, length; char name[33]; } n = {0};
    u32 bytes = 0;
    int ok = ReadFile(android, &n, 40, &bytes, 0);
    say("%s: %d, %d bytes, security %u, \"%s\"\n", what, ok, bytes, n.security, n.name);
}

static u32 ask(HANDLE h, u32 code, void* out, u32 room) {
    u32 in[4] = {0}, bytes = 0;
    if (!DeviceIoControl(h, code, in, sizeof in, out, room, &bytes, 0)) say("  request %x: error %u\n", code, GetLastError());
    return bytes;
}
static void set(HANDLE h, u32 code, u32 value) {
    u32 in[2] = {1, value}, out[4], bytes = 0;
    if (!DeviceIoControl(h, code, in, sizeof in, out, sizeof out, &bytes, 0)) say("  setting %x: error %u\n", code, GetLastError());
}
static u32 radio(HANDLE h, u32 phy) {
    u32 on = 9;
    set(h, 0x12C334, phy), ask(h, 0x12C1D4, &on, 4);
    return on;
}
static void news(HANDLE h) {
    static u8 m[512];
    u32 bytes = 0;
    int ok = ReadFile(h, m, sizeof m, &bytes, 0);
    say("  news: %d, %u, for radio %u: %u, %u\n", ok, *(u32*)m, *(u32*)(m + 12), m[16], m[17]);  // on the case, in Windows
}

void start(void) {
    static u8 list[2048];
    HANDLE a = CreateFileW(L"\\\\.\\NativeWiFiP\\ANDROID", 0x80000000, 3, 0, 3, 0, 0);
    present(a, "without the app's line");
    // The name comes before the network, here and below: between the lines there may be an answer, too, and it would be of a
    // network without a name, or of the one before.
    line("W 1 1 1 -58 5180 4865696D 0 0 -70 2412 436166C3A9\nN wifi 0 1 wlan0 1\n");
    present(a, "with it");
    line("W 1 1 1 -80 5180 4865696D 0 0 -70 2412 436166C3A9\nN none 0 0 - 2\n");
    present(a, "without a network");  // and not once more for the other signal
    line("W 1 0 1 -80 5180 4865696D 1 0 -70 2412 436166C3A9\nN wifi 0 1 wlan0 3\n");
    present(a, "in the other one");

    HANDLE h = CreateFileW(L"\\\\.\\NativeWiFiP\\{504E5400-0000-4000-8000-0000574C414E}", 0xC0000000, 3, 0, 3, 0, 0);
    say("the adapter: %d, another: %d\n", h != (HANDLE)-1,
        CreateFileW(L"\\\\.\\NativeWiFiP\\{504E5400-0000-4000-8000-000000000000}", 0xC0000000, 3, 0, 3, 0, 0) != (HANDLE)-1);
    const u32 bytes = ask(h, 0x124106, list, sizeof list);
    say("networks around: %d bytes, %d of %d\n", bytes, ((u32*)list)[0], ((u32*)list)[1]);
    say("radios: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    set(h, 0x12C334, 1), set(h, 0x12C1D4, 0);
    news(h);
    say("one off: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    line("W 1 1 0 -70 2412 436166C3A9\n");
    Sleep(500);
    say("Windows' switch stays: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    line("N none 0 0 - 4\nW 0\n");
    news(h), news(h);
    say("off in Android: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    line("W 1\n");
    news(h), news(h), news(h);
    say("on again: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    line("W 0\n");
    news(h), news(h), news(h);
    // As WlanSvc does it at its start, when it was on in the last session. It is off in Android, so it does not stay on.
    set(h, 0x12C334, 1), set(h, 0x12C1D4, 1);
    news(h), news(h);
    say("on by itself: %u %u %u\n", radio(h, 0), radio(h, 1), radio(h, 2));
    ExitProcess(0);
}
