// Another network, chosen in Windows' settings: only the user can do that in Android, in Android's own list. Until they have,
// Windows is joining (src/nt/wifi.cpp), and the network is behind the adapter with the cable, as before anybody has joined.
// Programs are without one only for the moment when Windows joins. Asked as wlanmsm.dll does it, while a program with the name
// of the settings runs: this one.
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);
IMPORT int GetOverlappedResult(HANDLE, void*, u32*, int);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT u32 GetLastError(void);
IMPORT u64 GetTickCount64(void);
IMPORT void Sleep(u32);
IMPORT u16* GetCommandLineW(void);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int TerminateProcess(HANDLE, u32);

typedef struct { u64 internal, high, offset; HANDLE event; } Overlapped;
static HANDLE h;

static void line(const char* s) {
    HANDLE f = CreateFileW(L"C:\\t\\wifi.in", 4, 3, 0, 4, 0, 0);  // append
    u32 n = 0;
    while (s[n]) ++n;
    WriteFile(f, s, n, &n, 0);
    CloseHandle(f);
}

static u32 request(u32 code, void* in, u32 length, void* out, u32 room, Overlapped* o) {
    o->event = CreateEventW(0, 1, 0, 0);
    return DeviceIoControl(h, code, in, length, out, room, 0, o) ? 0 : GetLastError();
}
static void now(u32 code, void* in, u32 length) {
    static u32 out[4];
    Overlapped o = {0};
    u32 bytes = 0;
    request(code, in, length, out, sizeof out, &o);
    if (!GetOverlappedResult(h, &o, &bytes, 1)) say("  request %x: error %u\n", code, GetLastError());
}

// Which adapter is connected: OID_GEN_MEDIA_CONNECT_STATUS, as every program can ask for it
static const char* network(void) {
    static HANDLE nic[2];
    static const char* const said[] = {"both adapters", "Wi-Fi", "the cable", "none"};
    u32 oid = 0x10114, status[2][3] = {{0}}, bytes = 0;  // {OID, length, value}
    if (!nic[0]) {
        nic[0] = CreateFileW(L"\\\\.\\GLOBALROOT\\Device\\{504E5400-0000-4000-8000-0000574C414E}", 0, 3, 0, 3, 0, 0);
        nic[1] = CreateFileW(L"\\\\.\\GLOBALROOT\\Device\\{504E5400-0000-4000-8000-000057495245}", 0, 3, 0, 3, 0, 0);
    }
    for (int i = 0; i < 2; ++i)
        if (!DeviceIoControl(nic[i], 0x17000E, &oid, 4, status[i], 12, &bytes, 0)) return "unknown";
    return said[(status[0][2] != 0) * 2 + (status[1][2] != 0)];
}

// What the adapter says until it is silent for a while: which messages, and why a network was left or a request failed.
static int quiet;
static void news(void) {
    static u8 m[512];
    static Overlapped o;
    static int open;
    if (!quiet) say("  news:");
    for (;;) {
        u32 bytes = 0;
        if (!open) o = (Overlapped){0}, o.event = CreateEventW(0, 1, 0, 0), ReadFile(h, m, sizeof m, 0, &o), open = 1;
        if (WaitForSingleObject(o.event, 400)) break;
        GetOverlappedResult(h, &o, &bytes, 0), open = 0;
        if (quiet) continue;
        say(" %u", *(u32*)m);
        if (*(u32*)m == 0) say(" (the network: %s)", network());
        if (*(u32*)m == 9) say(" (%u)", *(u32*)(m + 16));
    }
    if (!quiet) say("; the network: %s\n", network());
}

static void join(const char* what, const char* name, const char* first, const char* then, int cancel) {
    static u32 out[4];
    struct { u32 set, length; char name[32]; } ssid = {1, 0, {0}};
    u32 port[2] = {1, 0}, bytes = 0;
    while (name[ssid.length]) ssid.name[ssid.length] = name[ssid.length], ++ssid.length;
    now(0x12C118, &ssid, sizeof ssid);
    Overlapped o = {0};
    out[0] = 7;
    const u64 from = GetTickCount64();
    const u32 at_once = request(0x1280F8, port, 4, out, sizeof out, &o);
    say("%s: %u", what, at_once);
    if (first) Sleep(300), line(first);
    say(", open: %d, the network: %s", WaitForSingleObject(o.event, 700) != 0, network());
    if (then) line(then);
    if (cancel) now(0x1280FC, port, sizeof port);
    const int ok = GetOverlappedResult(h, &o, &bytes, 1);
    const u64 took = GetTickCount64() - from;
    say(", then %d with %x, %s\n", ok, out[0], took < 2000 ? "soon" : took < 8000 ? "a little later" : "late");
    news();
}

static HANDLE adapter(void) {
    return CreateFileW(L"\\\\.\\NativeWiFiP\\{504E5400-0000-4000-8000-0000574C414E}", 0xC0000000, 3, 0, 3, 0x40000000, 0);
}

static void ask_for_heim(void) {
    struct { u32 set, length; char name[32]; } heim = {1, 4, "Heim"};
    now(0x12C118, &heim, sizeof heim);
    now(0x1280F8, (u32[]){1, 0}, 4);
}

// Another process that has the adapter, and is ended: right after it has asked for a network, or when it has joined it.
static void killed(const char* when, int reads) {
    static u16 line[] = L"C:\\t\\SystemSettings.Phone.exe 0";
    struct { u32 size; u8 rest[100]; } si = {104};
    struct { HANDLE process, thread; u32 pid, tid; } pi;
    line[sizeof line / 2 - 2] = (u16)('0' + reads);
    HANDLE ready = CreateEventW(0, 1, 0, L"pocketnt-join");
    if (!CreateProcessW(0, line, 0, 0, 0, 0, 0, 0, &si, &pi)) say("CreateProcess: error %u\n", GetLastError());
    WaitForSingleObject(ready, 10000);
    say("a process that %s, the network: %s", when, network());
    TerminateProcess(pi.process, 1);
    WaitForSingleObject(pi.process, 10000);
    CloseHandle(ready);
    Sleep(500);
    say(", and soon after its end: %s\n", network());
}

#define HEIM "4865696D"
#define CAFE "436166C3A9"
void start(void) {
    const u16* args = GetCommandLineW();
    while (*args) ++args;
    if (args[-1] == '0' || args[-1] == '1') {
        const int reads = args[-1] == '1';
        h = adapter();
        ask_for_heim();
        if (reads) quiet = 1, news(), Sleep(500);
        SetEvent(CreateEventW(0, 1, 0, L"pocketnt-join"));
        Sleep(0xFFFFFFFF);
    }
    line("N wifi 0 1 wlan0 1\nW 1 1 1 -58 5180 " HEIM " 0 0 -70 2412 " CAFE "\n");
    Sleep(500);
    say("before Windows has opened the adapter, the network: %s\n", network());
    h = adapter();
    say("the adapter: %d, the network: %s\n", h != (HANDLE)-1, network());
    join("Android's own network", "Heim", 0, 0, 0);
    join("left alone", "Caf\xC3\xA9", 0, "W back\n", 0);
    join("the chosen one, without a name at first", "Caf\xC3\xA9", "N none 0 0 - 2\nW 1 0 1 -58 5180 " HEIM " 0 0 -70 2412 " CAFE "\nN wifi 0 1 wlan0 3\n",
         "W 1 1 0 -70 2412 " CAFE " 0 1 -58 5180 " HEIM "\n", 0);
    join("a third one", "Heim", 0, "W 1 1 1 -60 2412 446F7274 0 1 -58 5180 " HEIM " 0 0 -70 2412 " CAFE "\nN wifi 0 1 wlan0 4\n", 0);
    join("Wi-Fi turned off there", "Heim", 0, "W 0\nN none 0 0 - 5\n", 0);
    line("W 1 1 1 -58 5180 " HEIM " 0 0 -70 2412 " CAFE "\nN wifi 0 1 wlan0 6\n");
    news();
    join("Cancel in Windows", "Caf\xC3\xA9", 0, 0, 1);
    // A program could do this without end. With the last one that makes three lists within a minute, then there is none.
    for (int i = 0; i < 2; ++i) Sleep(2100), join("again", "Caf\xC3\xA9", 0, 0, 1);
    Sleep(2100);
    join("too often", "Caf\xC3\xA9", 0, 0, 0);
    u32 off[2] = {1, 0};
    now(0x12C1D4, off, sizeof off);  // the switch: there is no list for it either
    say("the switch, too often\n");
    news();
    // Turned on by the user while it is off in Android: on as long as they are in Android's panel, and off again if they have
    // not turned it on there.
    line("N none 0 0 - 7\nW 0\n");
    news();
    u32 on[2] = {1, 1};
    now(0x12C1D4, on, sizeof on);
    say("the switch, with Wi-Fi off in Android\n");
    news();
    line("W back\n");
    news();
    line("W 1 1 1 -58 5180 " HEIM " 0 0 -70 2412 " CAFE "\nN wifi 0 1 wlan0 8\n");
    news();
    // WlanSvc hangs, or is ended, just when it joins: programs are not offline for long.
    ask_for_heim();
    say("joined, and nobody asks for the news: the network: %s", network());
    Sleep(3500);
    say(", then %s\n", network());
    news();
    CloseHandle(h);
    Sleep(200);
    say("WlanSvc has left it, the network: %s", network());
    Sleep(3500);
    say(", then %s\n", network());
    killed("is joining", 0);
    killed("has joined", 1);
    ExitProcess(0);
}
