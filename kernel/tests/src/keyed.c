// Keyed mutexes (win32k/dxgk_mutex.cpp): whose turn it is with a shared texture, what goes from one holder to the next,
// and what the others get when a holder ends. The other process is ended by this one, or with "outside" by a signal.
// Also that every byte of a display mode is filled in: dxgi.dll takes a bit of the last four for stereo, and drops the mode.
// And that a graphics service nobody has written does not make its caller a GUI thread, like the others of its kind.
// link: kernelbase.dll win32u.dll
#include "test.h"

typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT u16* GetCommandLineW(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);

typedef struct { u32 adapter, luid[2], sources, precise; } Adapter;
typedef struct { u32 count; Adapter* list; } Adapters;
typedef struct { u32 adapter, pad, flags, device; u64 more[8]; } NewDevice;
typedef struct { u32 allocation; void* memory; const void* data; u32 size, more[3]; } Part;
typedef struct { u32 device, resource, global; const void* runtime; u32 runtime_size; const void* driver; u32 driver_size, count; Part* parts; u32 flags; HANDLE trace; } CreateTexture;
typedef struct { u32 allocation; u8* data; u32 size; u64 address, reserved[6]; } OpenPart;
typedef struct {
    u32 device;
    HANDLE handle;
    u32 count;
    OpenPart* parts;
    u32 runtime_size;
    void* runtime;
    u32 driver_size;
    void* driver;
    u32 all_size;
    void* all;
    u32 resource, mutex;
    void* mutex_data;
    u32 mutex_data_size, fence;
} OpenTexture;
typedef struct { u32 device, pad, type, flags; u64 by_type[8]; u32 global, pad2, sync; u64 more; } NewFence;
typedef struct { u64 value; u32 global, mutex; void* data; u32 size, flags; } Create;
typedef struct { u32 global, mutex; void* data; u32 size; } Open;
typedef struct { u32 mutex; u64 key; i64* timeout; u64 fence; void* data; u32 size; } Acquire;
typedef struct { u32 mutex; u64 key, fence; void* data; u32 size; } Release;
typedef struct { u32 width, height, format, rate, by, per, order, rotation, fixed, flags, more; } Mode;
typedef struct { u32 adapter, source; Mode* list; u32 count; } Modes;
IMPORT u32 NtGdiDdDDIEnumAdapters2(Adapters*);
IMPORT u32 NtGdiDdDDICreateDevice(NewDevice*);
IMPORT u32 NtGdiDdDDICreateAllocation(CreateTexture*);
IMPORT u32 NtGdiDdDDICreateSynchronizationObject(NewFence*);
IMPORT u32 NtGdiDdDDIShareObjects(u32, const u32*, void*, u32, HANDLE*);
IMPORT u32 NtGdiDdDDIOpenResourceFromNtHandle(OpenTexture*);
IMPORT u32 NtGdiDdDDICreateKeyedMutex2(Create*);
IMPORT u32 NtGdiDdDDIOpenKeyedMutex2(Open*);
IMPORT u32 NtGdiDdDDIAcquireKeyedMutex2(Acquire*);
IMPORT u32 NtGdiDdDDIReleaseKeyedMutex2(Release*);
IMPORT u32 NtGdiDdDDIDestroyKeyedMutex(const u32*);
IMPORT u32 NtGdiDdDDIGetDisplayModeList(Modes*);
IMPORT u32 NtGdiDdDDINetDispStopSessions(void*);  // Miracast: not implemented
#define AT(type, field, at) _Static_assert(__builtin_offsetof(type, field) == at, "not as in Windows")
AT(Create, mutex, 0xC); AT(Create, flags, 0x1C); AT(Open, size, 0x10); AT(Acquire, fence, 0x18); AT(Acquire, size, 0x28);
AT(Release, fence, 0x10); AT(Release, size, 0x20); AT(OpenTexture, resource, 0x50); AT(OpenTexture, mutex, 0x54); AT(OpenTexture, fence, 0x64);

static HANDLE ready, go;
static u32 device, adapter;

static u32 open_it(u32 global) {
    Open o = {global};
    u32 s = NtGdiDdDDIOpenKeyedMutex2(&o);
    if (s) say("not opened: %x\n", s);
    return o.mutex;
}
static u32 acquire(u32 mutex, u64 key, i32 ms, u64* fence, u32* data) {  // ms < 0: however long it takes
    i64 time = -10000ll * ms;
    Acquire a = {mutex, key, ms < 0 ? 0 : &time, 0, data, data ? 4 : 0};
    u32 s = NtGdiDdDDIAcquireKeyedMutex2(&a);
    if (fence) *fence = a.fence;
    return s;
}
static u32 release(u32 mutex, u64 key, u64 fence, u32 data) {
    Release r = {mutex, key, fence, &data, 4};
    return NtGdiDdDDIReleaseKeyedMutex2(&r);
}
static u32 create(u32 flags, u32* global) {
    static u32 first = 0x1234;
    Create c = {0, 0, 0, &first, 4, flags};
    u32 s = NtGdiDdDDICreateKeyedMutex2(&c);
    if (s) say("not made: %x\n", s);
    *global = c.global;
    return c.mutex;
}

static u32 number(const u16* t) {
    u32 v = 0;
    for (; *t; ++t) v = v * 16 + (*t <= '9' ? *t - '0' : *t - 'a' + 10);
    return v;
}
static void wait_ready(void) {
    if (WaitForSingleObject(ready, 10000)) say("the other process does not answer\n");
}
static ProcessInfo second(u32 global) {
    static u16 line[64];
    const u16* name = L"C:\\t\\keyed.exe o";
    int n = 0;
    while (*name) line[n++] = *name++;
    for (int i = 28; i >= 0; i -= 4) line[n++] = L"0123456789abcdef"[global >> i & 15];
    line[n] = 0;
    Startup su = {sizeof su};
    ProcessInfo pi = {0};
    if (!CreateProcessW(0, line, 0, 0, 1, 0, 0, 0, &su, &pi)) say("no second process: %d\n", GetLastError());
    wait_ready();
    return pi;
}
// The other process has the first turn, gives it on after a go, takes the next one and keeps it until it is killed.
static void other(u32 global) {
    u64 fence;
    u32 data = 0, m = open_it(global), s = acquire(m, 7, 5000, &fence, &data);
    say("  the other process has its turn: %x, with %d %x\n", s, (int)fence, data);
    SetEvent(ready);
    WaitForSingleObject(go, 10000);
    u32 gave = release(m, 8, 80, 0x8888);
    s = acquire(m, 9, 5000, &fence, &data);  // before it writes: from here on the first process only waits
    say("  and gave it on: %x\n", gave);
    say("  it has another one: %x, with %d %x\n", s, (int)fence, data);
    SetEvent(ready);
    WaitForSingleObject(go, 20000);
    say("  the other process was not killed\n");
    ExitProcess(1);
}

static void modes(void) {
    Mode list[2];
    memset(list, 0xFF, sizeof list);
    Modes m = {adapter, 0, list, 2};
    u32 s = NtGdiDdDDIGetDisplayModeList(&m);
    say("modes: %x, %d, format %d, flags %x %x, after it %x\n", s, m.count, list[0].format, list[0].flags, list[0].more, list[1].width);
}
static void behind_one_handle(void) {
    static u32 what[24] = {3, 16, 16, 1, 87, 64, 1024, 1};
    static u8 got[96];
    Part part = {0, 0, what, sizeof what};
    CreateTexture c = {device, 0, 0, 0, 0, 0, 0, 1, &part, 0x43};
    u32 s = NtGdiDdDDICreateAllocation(&c), global;
    NewFence f = {device, 0, 3, 3};
    u32 t = NtGdiDdDDICreateSynchronizationObject(&f);
    u32 all[3] = {c.resource, create(1, &global), f.sync};
    HANDLE h = 0;
    say("for an NT handle: texture %x, fence %x, the mutex has %s global handle", s, t, global ? "a" : "no");
    say(", all three %x\n", NtGdiDdDDIShareObjects(3, all, 0, 0x80000000, &h));
    acquire(all[1], 0, 1000, 0, 0);
    release(all[1], 3, 33, 0x3333);
    OpenPart parts[1] = {{0}};
    u32 mine = 0, data = 0;
    OpenTexture o = {device, h, 1, parts, 0, 0, 0, 0, sizeof got, got, 0, 0, &mine, 4};
    s = NtGdiDdDDIOpenResourceFromNtHandle(&o);
    say("opened: %x, a mutex %d, a fence %d", s, o.mutex && o.mutex != all[1], o.fence != 0);
    CloseHandle(h);
    NtGdiDdDDIDestroyKeyedMutex(&all[1]);
    u64 fence = 0;
    s = acquire(o.mutex, 3, 1000, &fence, &data);
    say(", its turn %x with %d %x after the maker's end\n", s, (int)fence, data);
}

void start(void) {
    ready = CreateEventW(0, 0, 0, L"keyed-ready"), go = CreateEventW(0, 0, 0, L"keyed-go");
    const u16 *begin = GetCommandLineW(), *line = begin;
    while (*line) ++line;
    if (line - begin > 9 && line[-9] == 'o') other(number(line - 8));
    int outside = line - begin > 8 && line[-8] == ' ';
    Adapter list[4];
    Adapters a = {4, list};
    u32 s = NtGdiDdDDIEnumAdapters2(&a);
    NewDevice d = {adapter = list[0].adapter};
    if (s || (s = NtGdiDdDDICreateDevice(&d))) say("no device: %x\n", s);
    device = d.device;

    modes();
    u8* teb;
    __asm__("mov %0, x18" : "=r"(teb));
    s = NtGdiDdDDINetDispStopSessions(0);
    say("not implemented: %x, a GUI thread: %d\n", s, *(u64*)(teb + 0x78) != 0);  // Win32ThreadInfo
    u32 global, data = 0, first = create(0, &global), again = open_it(global);
    u64 fence = 99;
    say("another key: %x\n", acquire(first, 1, 50, 0, 0));
    s = acquire(first, 0, 1000, &fence, &data);
    say("the key it was made with: %x, with %d %x\n", s, (int)fence, data);
    say("once more: %x", acquire(first, 0, 50, 0, 0));
    say(", by another handle: %x", acquire(again, 0, 50, 0, 0));
    say(", given back by that one: %x\n", release(again, 5, 1, 1));
    say("given back: %x", release(first, 5, 77, 0xABCD));
    say(", and again: %x\n", release(first, 5, 1, 1));
    s = acquire(again, 5, 1000, &fence, &data);
    say("the other handle: %x, with %d %x\n", s, (int)fence, data);
    release(again, 7, 70, 0x7777);

    ProcessInfo pi = second(global);
    say("it is not my turn: %x\n", acquire(first, 8, 50, 0, 0));
    SetEvent(go);
    s = acquire(first, 8, -1, &fence, &data);
    say("mine: %x, with %d %x\n", s, (int)fence, data);
    release(first, 9, 90, 0x9999);
    wait_ready();
    if (outside) say("busy %d\n", pi.pid / 8);
    else TerminateProcess(pi.process, 5);
    say("its holder is killed: %x\n", acquire(first, 10, -1, 0, 0));

    u32 left = create(0, &global), right = open_it(global);
    acquire(left, 0, 1000, 0, 0);
    say("destroyed by its holder: %x", NtGdiDdDDIDestroyKeyedMutex(&left));
    say(", the other gets %x\n", acquire(right, 1, 1000, 0, 0));
    say("no such mutex: %x %x %x\n", acquire(left, 0, 10, 0, 0), release(left, 0, 0, 0), NtGdiDdDDIDestroyKeyedMutex(&left));
    behind_one_handle();
    ExitProcess(0);
}
