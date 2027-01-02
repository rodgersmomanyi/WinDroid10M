// FlushProcessWriteBuffers: the other threads pass a memory barrier, so that one of them that takes a lock often needs none of its own.
// Garbage collectors stop their threads in this way. Android 8 and 9 do not let an app use Linux's membarrier(), and the kernel does
// it by hand (src/trap.cpp). One thread runs and never calls anything, one is in calls all the time, and one waits for good.
// With an argument the call is left out, in more rounds: then the lock has to fail (about once in 40,000), or the test shows nothing.
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void FlushProcessWriteBuffers(void);
IMPORT int SwitchToThread(void);
IMPORT const u16* GetCommandLineW(void);

static _Alignas(128) volatile u32 g_inside;  // the one that is often in the lock says so, without a barrier
static _Alignas(128) volatile u32 g_wanted;  // the other one wants it
static _Alignas(128) volatile u32 g_end;
static _Alignas(128) u32 g_owner;  // guarded by the lock
static u32 g_entered, g_both;

static u32 often(void* arg) {
    while (!g_end) {
        g_inside = 1;
        __asm__ volatile("" ::: "memory");  // for the compiler only
        if (!__atomic_load_n(&g_wanted, __ATOMIC_ACQUIRE)) {
            if (__atomic_exchange_n(&g_owner, 1, __ATOMIC_RELAXED)) __atomic_add_fetch(&g_both, 1, __ATOMIC_RELAXED);
            ++g_entered;
            __atomic_store_n(&g_owner, 0, __ATOMIC_RELAXED);
        }
        __atomic_store_n(&g_inside, 0, __ATOMIC_RELEASE);
    }
    return 0;
}
static u32 in_calls(void* arg) {
    while (!g_end) SwitchToThread();
    return 0;
}
static u32 waits(void* arg) { return WaitForSingleObject(arg, 0xFFFFFFFF); }

void start(void) {
    const u16* line = GetCommandLineW();
    int without = 0;
    for (; *line; ++line) without |= line[0] == ' ' && line[1] == 'x';
    u32 id;
    HANDLE runs = CreateThread(0, 0, often, 0, 0, &id), calls = CreateThread(0, 0, in_calls, 0, 0, &id);
    CreateThread(0, 0, waits, runs, 0, &id);
    const u32 rounds = without ? 3000000 : 300000;
    u32 began = GetTickCount();
    for (u32 i = 0; i < rounds; ++i) {
        for (u32 until = g_entered + 20; (i32)(__atomic_load_n(&g_entered, __ATOMIC_RELAXED) - until) < 0;) {}  // it has been there again
        g_wanted = 1;
        without ? (void)0 : FlushProcessWriteBuffers();
        while (__atomic_load_n(&g_inside, __ATOMIC_ACQUIRE)) {}
        if (__atomic_exchange_n(&g_owner, 1, __ATOMIC_RELAXED)) __atomic_add_fetch(&g_both, 1, __ATOMIC_RELAXED);
        for (volatile int k = 0; k < 50; ++k) {}
        __atomic_store_n(&g_owner, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&g_wanted, 0, __ATOMIC_RELEASE);
    }
    u32 took = GetTickCount() - began;
    g_end = 1;
    WaitForSingleObject(runs, 10000), WaitForSingleObject(calls, 10000);
    say("%d times in the lock, both at once: %s, %d ms\n", rounds, g_both ? "YES" : "never", took);
    ExitProcess(0);
}
