// The SIM cards as Windows' CellularAPI.dll asks for them (\\?\PntRil): what is answered, what is told when they change, and that
// calls, messages and the card's numbers are refused. The lines come from this program itself, as in phone.c. At the end the
// driver of the modems' network adapters (\\.\WwanProt), which has none.
// link: kernelbase.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT u32 RegGetValueW(HANDLE, const u16*, const u16*, u32, u32*, void*, u32*);

static HANDLE g_ril;
static u32 g_in[256], g_bytes;  // what came last: the type, then for an answer the result, the command, the context and the data
enum { kData = 5 };

static void line(const char* s) {
    HANDLE f = CreateFileW(L"C:\\t\\ril.in", 4, 7, 0, 4, 0, 0);
    u32 n = 0, done;
    while (s[n]) ++n;
    WriteFile(f, s, n, &done, 0);
    CloseHandle(f);
}
static void next(void) {
    memset(g_in, 0, sizeof g_in);
    if (!ReadFile(g_ril, g_in, sizeof g_in, &g_bytes, 0)) say("read: error %d\n", GetLastError());
}
// 1: answered, 2: refused
static u32 ask(u32 command, u32 a, u32 b) {
    u32 m[6] = {3, command, 0x1234, 0, a, b}, done;
    if (!WriteFile(g_ril, m, sizeof m, &done, 0)) say("write: error %d\n", GetLastError());
    next();
    if (g_in[0] != 4 || g_in[2] != command || g_in[3] != 0x1234) say("not the answer to %d: type %d, command %d\n", command, g_in[0], g_in[2]);
    return g_in[1];
}
static void registration(const u32* d) {
    const u16* name = (const u16*)(d + 14);
    say("registration of %d: status %d, system %x, name %x %x, '%S', network %d-%d\n", d[2], d[4], d[7], name[0], name[1], name + 48, d[54], d[55]);
}
static void signal(const u32* d) { say("signal of %d: system %x, %d bars\n", d[2], d[3], d[4]); }
static void slots(const u32* d) { say("slots: %d, the first %d, the second %d\n", d[2], d[3], d[2] > 1 ? d[4] : 0); }
static void state(void) {
    for (u32 i = 0; i < 2; ++i) {
        if (ask(44, i, 0) == 1) registration(g_in + kData);
        if (ask(45, i, 0) == 1) signal(g_in + kData);
    }
}
static void told(int n) {
    while (n--) {
        next();
        const u32* d = g_in + 2;
        if (g_in[0] != 5) say("no notification: %d\n", g_in[0]);
        else if (g_in[1] == 0x10000104) say("told: "), slots(d);
        else if (g_in[1] == 0x1000010D) say("told: "), registration(d);
        else if (g_in[1] == 0x10000114) say("told: "), signal(d);
        else say("told: %x\n", g_in[1]);
    }
}

void start(void) {
    g_ril = CreateFileW(L"\\\\?\\PntRil", 0xC0000000, 3, 0, 3, 0, 0);
    if (g_ril == (HANDLE)-1) say("open: error %d\n", GetLastError()), ExitProcess(1);
    say("no card: %d\n", ask(13, 0, 0));
    // Lines that are broken, or of more cards than Windows can have, count for nothing.
    line("C 3 1 0 3 4 00101 41 1 0 3 4 00101 41 1 0 3 4 00101 41\nC 1 1 0\nC 2 1 0 3 4 00101 54657374 1 1 9 3 310260 c389\n");
    for (int i = 0; i < 250 && ask(13, 1, 0) != 1; ++i) Sleep(20);
    u32 r = ask(13, 0, 0);
    say("two cards: %d, application %x of type %d, number given: %d\n", r, g_in[kData + 9], g_in[kData + 10], g_in[kData + 1] & 1);
    ask(12, 0, 0), slots(g_in + kData);
    state();
    r = ask(21, 0x100, 1);
    say("the lock of a card: %d, state %d\n", r, g_in[kData + 4]);

    // 5G stands as LTE, so that only the signal is another one.
    line("C 2 1 0 5 0 00101 54657374 1 1 5 3 310260 c389\n"), told(1);
    line("C 2 0 0 0 0 - - 1 1 5 3 310260 c389\n"), told(2);
    line("C 0\n"), told(3);

    // No such slot, no such card
    say("other slots: %d %d %d %d %d\n", ask(13, 2, 0), ask(44, 2, 0), ask(44, ~0u, 0), ask(45, ~0u, 0), ask(13, ~0u, 0));
    say("other cards: %d %d %d\n", ask(21, 0xFF, 1), ask(21, 0x102, 1), ask(21, ~0u, 1));
    line("C 1 1 0 3 4 00101 54657374\n"), told(3);
    say("the card's numbers: %d %d\n", ask(19, 0x100, 0), ask(27, 0x100, 0));
    say("a call: %d, a message: %d\n", ask(49, 0, 0), ask(79, 0, 0));
    u32 done, half[2] = {3, 44};
    r = WriteFile(g_ril, half, sizeof half, &done, 0);
    say("half a request: %d, error %d\n", r, GetLastError());
    // Without a card no dialog says so at each start.
    u32 prompt = 9, size = sizeof prompt;
    RegGetValueW((HANDLE)(i64)(i32)0x80000002, L"SOFTWARE\\Microsoft\\PolicyManager\\current\\device\\Experience",
                 L"AllowSIMErrorDialogPromptWhenNoSIM", 0x10, 0, &prompt, &size);
    say("a dialog about no card: %d\n", prompt);
    // The driver of the modems' network adapters has none, and takes no other request.
    HANDLE wwan = CreateFileW(L"\\\\.\\WwanProt", 0xC0000000, 3, 0, 3, 0, 0);
    u32 count = 99;
    r = DeviceIoControl(wwan, 0x12C824, 0, 0, &count, 4, &done, 0);
    say("adapters of a modem: %d, %d\n", r, count);
    r = DeviceIoControl(wwan, 0x12C824, 0, 0, &count, 3, &done, 0);
    say("with no room for the number: %d, error %d\n", r, GetLastError());
    r = DeviceIoControl(wwan, 0x12C808, half, sizeof half, 0, 0, &done, 0);
    say("something else: %d, error %d\n", r, GetLastError());
    ExitProcess(0);
}
