// What Windows says of the processor: no more than there is (on the VM both that are looked for: 30 AES and SHA, 31 CRC32), and
// nothing that Windows of this build does not know (from 32 on). And what it says of the memory that is built in, from the
// tables of the firmware (Settings, About), and of a network adapter to a program without rights. And since when it runs: the same
// for everybody each time, as programs find a process by its id and the time it was started at. And of the memory's nodes: one, also to
// who has room for the number only.
// link: ntdll.dll kernelbase.dll
#include "test.h"

IMPORT i32 IsProcessorFeaturePresent(u32);
IMPORT i32 GetPhysicallyInstalledSystemMemory(u64*);
IMPORT i32 GlobalMemoryStatusEx(void*);
IMPORT u32 GetSystemFirmwareTable(u32, u32, void*, u32);
IMPORT u32 EnumSystemFirmwareTables(u32, void*, u32);
IMPORT i32 NtQuerySystemInformation(u32, void*, u32, u32*);
IMPORT i32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT u32 GetCurrentProcessId(void);
IMPORT int GetNumaHighestNodeNumber(u32*);
IMPORT int GetNumaNodeProcessorMaskEx(u16, void*);
IMPORT u32 GetModuleFileNameW(void*, u16*, u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT const u16* GetCommandLineW(void);
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);

#define RSMB 0x52534D42u

static void memory(void) {
    u64 kb = 0;
    struct { u32 size, load; u64 total, rest[7]; } now = {.size = 64};
    i32 ok = GetPhysicallyInstalledSystemMemory(&kb);
    GlobalMemoryStatusEx(&now);
    say("memory: %d, %s, %s\n", ok, kb >= now.total >> 10 ? "all that Windows has" : "LESS THAN WINDOWS HAS", kb && kb % 1024 == 0 ? "whole MB" : "NOT WHOLE");

    static u8 b[256];
    u32 ids[2] = {7, 7}, n = EnumSystemFirmwareTables(RSMB, ids, sizeof ids);
    say("tables: %d bytes, %d\n", n, ids[0]);
    memset(b, 0xCC, sizeof b);
    n = GetSystemFirmwareTable(RSMB, 0, 0, 0);
    say("table: %d bytes, with a byte too few %d", n, GetSystemFirmwareTable(RSMB, 0, b, n - 1));
    say(" and %s", b[0] == 0xCC ? "nothing written" : "WRITTEN");
    say(", with room %d, one byte more %s\n", GetSystemFirmwareTable(RSMB, 0, b, sizeof b), b[n] == 0xCC ? "is free" : "IS WRITTEN");
    // {bytes; version; u32 length}, then structures: type, length, handle, fields, strings up to two zeros
    const u32 length = *(u32*)(b + 4), end = 8 + length;
    say("  version %d.%d, %s:", b[1], b[2], end == n ? "the length is right" : "THE LENGTH IS WRONG");
    for (u32 at = 8; at + 4 <= end && b[at + 1] >= 4;) {
        say(" type %d of %d", b[at], b[at + 1]);
        at += b[at + 1];
        while (at + 2 <= end && (b[at] || b[at + 1])) ++at;
        at += 2;
        if (at == end) say(", and the end\n");
    }
    // Others are not there, and a request too short is refused.
    say("  ACPI: %d, a table 1: %d\n", GetSystemFirmwareTable(0x41435049, 0, b, sizeof b), GetSystemFirmwareTable(RSMB, 1, b, sizeof b));
    u32 q[4] = {RSMB, 1, 0, 0}, need = 0;
    i32 s = NtQuerySystemInformation(0x4C, q, 12, &need);
    say("  no room for the question: %x", s);
    s = NtQuerySystemInformation(0x4C, q, 16, &need);
    say(", for the answer: %x, %s\n", s, need == 16 + n && q[3] == n ? "and how much it needs" : "NOT HOW MUCH IT NEEDS");
}

// IOCTL_NDIS_QUERY_SELECTED_STATS: {OID, length, value} for each OID that is known, one after the other. The adapter's address
// is the one that Android gives to all apps, not the phone's.
static void adapter(void) {
    HANDLE h = CreateFileW(L"\\\\.\\GLOBALROOT\\Device\\{504E5400-0000-4000-8000-000057495245}", 0, 3, 0, 3, 0, 0);
    u32 oids[3] = {0x01010102, 0x7777, 0x0001010C}, n = 0;  // OID_802_3_CURRENT_ADDRESS, none, OID_GEN_VENDOR_ID
    static u8 b[64];
    i32 ok = DeviceIoControl(h, 0x17000E, oids, sizeof oids, b, sizeof b, &n, 0);
    say("adapter: %d, %d bytes\n", ok, n);
    for (u32 at = 0; ok && at + 8 <= n;) {
        u32 oid, length;
        memcpy(&oid, b + at, 4), memcpy(&length, b + at + 4, 4);
        say("  %x:", oid);
        for (at += 8; length-- && at < n; ++at) say(" %x", b[at]);
        say("\n");
    }
    memset(b, 0xCC, sizeof b);
    ok = DeviceIoControl(h, 0x17000E, oids, sizeof oids, b, 10, &n, 0);
    say("  no room: %d, error %d, %s\n", ok, GetLastError(), b[10] == 0xCC ? "nothing behind it" : "WRITTEN BEHIND IT");
}

// SystemNumaProcessorMap and SystemNumaAvailableMemory: {highest node, 0, an entry of 16 or 8 bytes for each node}.
static void nodes(void) {
    static const u32 room[] = {0, 3, 4, 8, 0x10, 0x18, 0x408};
    static u8 b[0x410] __attribute__((aligned(8)));
    u32 highest = 77;
    struct { u64 mask; u16 group, rest[3]; } a = {0, 7};
    i32 ok = GetNumaHighestNodeNumber(&highest);
    say("nodes: %d, the highest %d", ok, highest);
    ok = GetNumaNodeProcessorMaskEx(0, &a);
    say("; processors of the first: %d, %s, group %d\n", ok, a.mask ? "some" : "NONE", a.group);
    for (u32 c = 0x37; c <= 0x3C; c += 5) {
        say("  class %x:", c);
        for (u32 i = 0; i < sizeof room / sizeof *room; ++i) {
            memset(b, 0xCC, sizeof b);
            u32 n = 0x77, end = sizeof b;
            const i32 s = NtQuerySystemInformation(c, b, room[i], &n);
            while (end && b[end - 1] == 0xCC) --end;
            say(" %x: %x %x%s%s", room[i], s, n, end > room[i] ? " WRITTEN BEHIND IT" : "", s >= 0 && *(u32*)b ? " MORE THAN ONE" : "");
            if (n > 8) say(" %s", *(u64*)(b + 8) && *(u64*)(b + 8) != 0xCCCCCCCCCCCCCCCC ? "entry" : "NO ENTRY");
            say(i + 1 < sizeof room / sizeof *room ? "," : "\n");
        }
    }
}

static u64 started_at(void) {
    u64 t[6] = {0};  // {boot time, time, time zone, ...}
    NtQuerySystemInformation(3, t, sizeof t, 0);
    return t[0];
}
// When the process was started, from the list of all.
static u64 listed(HANDLE pid) {
    static u8 b[1 << 20];
    if (NtQuerySystemInformation(5, b, sizeof b, 0) < 0) return 0;
    for (u8* p = b;; p += *(u32*)p) {
        if (*(HANDLE*)(p + 0x50) == pid) return *(u64*)(p + 0x20);
        if (!*(u32*)p) return 0;
    }
}
static u64 created(HANDLE process) {
    u64 t[4] = {0};
    NtQueryInformationProcess(process, 4, t, sizeof t, 0);
    return t[0];
}
static void times(void) {
    const u64 boot = started_at();
    u32 others = 0, unlike = 0, code = 0;
    for (u32 i = 0; i < 20000; ++i) others += started_at() != boot;
    say("boot time: %s", others ? "NOT ALWAYS THE SAME" : "always the same");
    static u16 self[300];
    static STARTUP su = {sizeof su};
    STARTED child = {0};
    GetModuleFileNameW(0, self, 300);
    u16 line[] = L"cpu child";
    if (!CreateProcessW(self, line, 0, 0, 0, 0, 0, 0, &su, &child)) say(", no child: error %d", GetLastError());
    for (u32 i = 0; i < 200; ++i) {
        const u64 me = created((HANDLE)-1);
        unlike += !me || me != listed((HANDLE)(u64)GetCurrentProcessId());
    }
    WaitForSingleObject(child.process, 10000);
    GetExitCodeProcess(child.process, &code);
    say(", for a child %s\n", code == (u32)boot ? "too" : "ANOTHER");
    say("this process: %s\n", unlike ? "STARTED AT ANOTHER TIME IN THE LIST OF ALL" : "started at the same time in the list of all");
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    if (line[-1] == 'd') ExitProcess((u32)started_at());  // "cpu child"
    say("features:");
    for (u32 i = 0; i < 64; ++i)
        if (IsProcessorFeaturePresent(i)) say(" %d", i);
    say("\n");
    memory();
    adapter();
    nodes();
    times();
    ExitProcess(0);
}
