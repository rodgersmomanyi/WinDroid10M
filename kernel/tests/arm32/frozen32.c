// ARM32: an app that is suspended and goes on, again and again. While it is suspended its translators throw their code away
// (trim_jit), wherever its threads were at that time: in nested calls, in code that was changed a moment ago, or waiting for a
// translator, of which run.sh allows fewer than there are threads. Every sum has to be right, and every thread has to go on.
//   frozen32.exe          starts itself again in a job, and suspends that
//   frozen32.exe child    works until the event is set
// link: kernelbase.dll ntdll.dll
#include "arm32.h"
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } Started;
typedef struct { u32 what; u8 freeze, swap; u16 reserved; u64 filter; } Freeze;
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, Started*);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT HANDLE CreateThread(void*, u32, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void Sleep(u32);
IMPORT i32 NtCreateJobObject(HANDLE*, u32, void*);
IMPORT i32 NtAssignProcessToJobObject(HANDLE, HANDLE);
IMPORT i32 NtSetInformationJobObject(HANDLE, u32, void*, u32);

enum { kDepth = 40, kGroups = 100, kSize = 16, kThreads = 6, kTurns = 60 };  // functions in a chain, chains, bytes each
static u8* code;
static volatile u32 stop;
typedef struct { u32 wrong, rounds, old; u16* own; } Worker;
static Worker workers[kThreads];

// push {r4, lr}; adds r0, #a; bl next; adds r0, #b; pop {r4, pc}. The last of a chain: adds r0, #a; bx lr
static void make(void) {
    for (u32 i = 0; i < kDepth * kGroups; ++i) {
        u16* at = (u16*)(code + i * kSize);
        const u32 a = i * 7 & 0xFF, b = i * 13 & 0xFF;
        if (i % kDepth == kDepth - 1) {
            at[0] = (u16)(0x3000 | a), at[1] = 0x4770;
            continue;
        }
        const u32 to = kSize - 8;  // from behind the bl to the next
        at[0] = 0xB510, at[1] = (u16)(0x3000 | a), at[2] = 0xF000, at[3] = (u16)(0xF800 | to >> 1);
        at[4] = (u16)(0x3000 | b), at[5] = 0xBD10;
    }
    FlushInstructionCache((HANDLE)-1, code, kDepth * kGroups * kSize);
}
static u32 sum_of(u32 group) {
    u32 s = group;
    for (u32 i = group * kDepth; i < (group + 1) * kDepth; ++i) s += (i * 7 & 0xFF) + (i % kDepth == kDepth - 1 ? 0 : i * 13 & 0xFF);
    return s;
}
static u32 work(void* mine) {
    Worker* w = mine;
    while (!stop) {
        for (u32 g = 0; g < kGroups; ++g) {
            u32 (*chain)(u32) = (void*)((u32)code + g * kDepth * kSize | 1);
            if (chain(g) != sum_of(g)) ++w->wrong;
        }
        const u32 value = w->rounds & 0xFF;  // movs r0, #value; bx lr
        w->own[0] = (u16)(0x2000 | value), w->own[1] = 0x4770;
        FlushInstructionCache((HANDLE)-1, w->own, 4);
        if (((u32(*)(void))((u32)w->own | 1))() != value) ++w->old;
        ++w->rounds;
        if (w->rounds % 16 == 0) Sleep(0);
    }
    return 0;
}
static u32 child(void) {
    code = VirtualAlloc(0, (kDepth * kGroups * kSize + kThreads * 4096 + 0xFFF) & ~0xFFFu, 0x3000, 0x40);
    make();
    HANDLE t[kThreads], end = CreateEventW(0, 1, 0, L"frozen32-end"), ready = CreateEventW(0, 1, 0, L"frozen32-ready");
    for (int i = 0; i < kThreads; ++i) {
        workers[i].own = (u16*)(code + ((kDepth * kGroups * kSize + 0xFFF) & ~0xFFF) + i * 4096);
        t[i] = CreateThread(0, 0, work, &workers[i], 0, 0);
    }
    for (int i = 0; i < kThreads; ++i) while (!*(volatile u32*)&workers[i].rounds) Sleep(1);
    SetEvent(ready);
    WaitForSingleObject(end, 60000);
    u32 before[kThreads], late = 0, wrong = 0, old = 0;
    for (int i = 0; i < kThreads; ++i) before[i] = workers[i].rounds;
    for (int i = 0; i < kThreads; ++i)
        for (u32 since = GetTickCount(); *(volatile u32*)&workers[i].rounds == before[i];) {
            if (GetTickCount() - since > 10000) { ++late; break; }
            Sleep(1);
        }
    stop = 1;
    for (int i = 0; i < kThreads; ++i) WaitForSingleObject(t[i], 10000), wrong += workers[i].wrong, old += workers[i].old;
    say("wrong sums: %d, old code: %d, threads that did not go on: %d\n", wrong, old, late);
    return 5;
}

void start(void) {
    const u16* c = GetCommandLineW();
    while (*c && *c != ' ') ++c;
    while (*c == ' ') ++c;
    if (*c == 'c') ExitProcess(child());

    u16 self[260], line[300];
    int n = 0;
    Startup s = {sizeof s};
    Started p;
    HANDLE job, end = CreateEventW(0, 1, 0, L"frozen32-end"), ready = CreateEventW(0, 1, 0, L"frozen32-ready");
    GetModuleFileNameW(0, self, 260);
    for (const u16* a = self; *a; ++a) line[n++] = *a;
    for (const u16* a = L" child"; *a; ++a) line[n++] = *a;
    line[n] = 0;
    NtCreateJobObject(&job, 0x1F003F, 0);
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) say("does not start: error %d\n", GetLastError()), ExitProcess(1);
    NtAssignProcessToJobObject(job, p.process);
    say("ready: %x\n", WaitForSingleObject(ready, 20000));
    u32 failed = 0;
    for (u32 i = 0; i < kTurns; ++i) {
        for (int on = 1; on >= 0; --on) {
            Freeze f = {1, (u8)on, 0, 0, 0};
            if (NtSetInformationJobObject(job, 18, &f, sizeof f)) ++failed;
            Sleep(on ? i % 4 * 5 : 5 + i % 7 * 5);  // some go on at once
        }
    }
    say("suspended %d times, %d refused\n", kTurns, failed);
    SetEvent(end);
    u32 how = 0;
    say("ended: %x", WaitForSingleObject(p.process, 30000));
    GetExitCodeProcess(p.process, &how);
    say(" with %d\n", how);
    TerminateProcess(p.process, 1);
    ExitProcess(0);
}
