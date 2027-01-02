// Ends processes, threads and jobs that are busy in the kernel, over and over, and looks whether what they shared
// with others is still whole. "ends N": N rounds of each, 20 without it; "ends threads N", "ends jobs N" and
// "ends processes N": only of those. "ends keep N": keeps four busy processes
// running for N seconds, for somebody else to kill them.
// link: kernelbase.dll minuser.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u64 a, b, c, d; u32 faults, total, active, terminated; } ACCOUNTING;

IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT u32 GetCurrentProcessId(void);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT int TerminateThread(HANDLE, u32);
IMPORT int GetExitCodeThread(HANDLE, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE OpenEventW(u32, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT HANDLE CreateMutexW(void*, int, const u16*);
IMPORT HANDLE OpenMutexW(u32, int, const u16*);
IMPORT HANDLE CreateSemaphoreW(void*, i32, i32, const u16*);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT int ReleaseSemaphore(HANDLE, i32, i32*);
IMPORT int CreatePipe(HANDLE*, HANDLE*, void*, u32);
IMPORT i32 NtCreateJobObject(HANDLE*, u32, void*);
IMPORT i32 NtAssignProcessToJobObject(HANDLE, HANDLE);
IMPORT i32 NtTerminateJobObject(HANDLE, i32);
IMPORT i32 NtQueryInformationJobObject(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationJobObject(HANDLE, u32, void*, u32);
IMPORT u32 RegCreateKeyExW(HANDLE, const u16*, u32, void*, u32, u32, void*, HANDLE*, u32*);
IMPORT u32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT u32 RegCloseKey(HANDLE);
IMPORT HANDLE CreateWindowExW(u32, const u16*, const u16*, u32, int, int, int, int, HANDLE, HANDLE, HANDLE, void*);
IMPORT int DestroyWindow(HANDLE);

static u16 g_self[260];
static int g_failed;
static volatile u32 g_begun;  // threads that are past their initialization
static u32 g_seed = 12345;
static u32 any(u32 n) { return (g_seed = g_seed * 1103515245u + 12345u) / 65536u % n; }

static void name(u16* out, char kind, u32 pid, u32 i) {
    static const char* hex = "0123456789abcdef";
    const char* p = "ends-";
    while (*p) *out++ = (u8)*p++;
    *out++ = (u8)kind;
    for (int k = 28; k >= 0; k -= 4) *out++ = (u8)hex[pid >> k & 15];
    *out++ = '-';
    for (int k = 12; k >= 0; k -= 4) *out++ = (u8)hex[i >> k & 15];
    *out = 0;
}

static void check(const char* what, int ok, u32 got) {
    if (ok) return;
    if (++g_failed <= 10) say("FAILED %s: %x\n", what, got);
}

static void given_back(const char* what, HANDLE mutex) {
    u32 w = WaitForSingleObject(mutex, 3000);
    check(what, w == 0 || w == 0x80 /* WAIT_ABANDONED */, w);
}

// Makes, uses and drops all kinds of things that other processes see. Has a mutex of its own until something ends it.
static u32 busy(void* what) {
    u32 pid = GetCurrentProcessId(), me = (u32)(u64)what, value = 0;
    HANDLE key = 0;
    u16 mine[40];
    name(mine, 'h', pid, me);
    HANDLE mutex = CreateMutexW(0, 1, mine);
    if (GetLastError() == 183) given_back("the mutex of a thread that was ended", mutex);  // ERROR_ALREADY_EXISTS: the one before had it
    ++g_begun;
    RegCreateKeyExW((HANDLE)(u64)0x80000001, L"Software\\ends", 0, 0, 1 /* volatile */, 0xF003F, 0, &key, 0);
    for (u32 i = 0;; ++i) {
        u16 n[40];
        HANDLE h[6] = {0};
        name(n, 'e', pid, me * 256 + i % 16);
        h[0] = CreateEventW(0, 1, 0, n);
        SetEvent(h[0]);
        name(n, 's', pid, me * 256 + i % 16);
        h[1] = CreateSemaphoreW(0, 0, 100, n);
        ReleaseSemaphore(h[1], 1, 0);
        name(n, 'm', pid, me * 256 + i % 16);
        h[2] = CreateMutexW(0, 1, n);
        name(n, 'f', pid, me * 256 + i % 16);
        h[3] = CreateFileMappingW((HANDLE)-1, 0, 4, 0, 65536, n);
        CreatePipe(&h[4], &h[5], 0, 0);
        if (key) RegSetValueExW(key, L"value", 0, 4, &value, 4), ++value;
        if (!me) DestroyWindow(CreateWindowExW(0, L"Static", L"ends", 0, 0, 0, 10, 10, 0, 0, 0, 0));
        for (int k = 0; k < 6; ++k)
            if (h[k]) CloseHandle(h[k]);
    }
}

static int run(const u16* how, STARTED* p) {
    u16 line[300];
    STARTUP s = {sizeof s};
    int n = 0;
    line[n++] = '"';
    for (const u16* c = g_self; *c; ++c) line[n++] = *c;
    line[n++] = '"';
    line[n++] = ' ';
    while (*how) line[n++] = *how++;
    line[n] = 0;
    if (CreateProcessW(g_self, line, 0, 0, 0, 0, 0, 0, &s, p)) return 1;
    say("CreateProcess: error %d\n", GetLastError());
    return 0;
}

// The mutexes that the two threads of a busy process have.
static void find_mutexes(u32 pid, HANDLE* two) {
    u16 n[40];
    for (u32 k = 0; k < 2; ++k) {
        name(n, 'h', pid, k);
        for (u32 end = GetTickCount() + 10000; !(two[k] = OpenMutexW(0x100001, 0, n)) && (i32)(end - GetTickCount()) > 0;) Sleep(1);
        check("a busy process has its mutexes", two[k] != 0, k);
    }
}
static void mutexes_back(HANDLE* two) {
    for (u32 k = 0; k < 2; ++k) {
        if (!two[k]) continue;
        given_back(k ? "the mutex of another thread" : "the mutex of the main thread", two[k]);
        CloseHandle(two[k]);
    }
}

static int has(const u16* text, const char* word) {
    for (; *text; ++text) {
        int i = 0;
        while (word[i] && text[i] == (u8)word[i]) ++i;
        if (!word[i]) return 1;
    }
    return 0;
}
static u32 number(const u16* text, u32 otherwise) {
    u32 v = 0;
    int any_digit = 0;
    const u16* last = text;
    for (const u16* p = text; *p; ++p) if (*p == ' ') last = p + 1;
    for (; *last >= '0' && *last <= '9'; ++last) v = v * 10 + (*last - '0'), any_digit = 1;
    return any_digit ? v : otherwise;
}

static void end_processes(u32 rounds) {
    u32 worst = 0;
    for (u32 i = 0; i < rounds; ++i) {
        STARTED p;
        HANDLE mutexes[2] = {0};
        if (!run(L"busy", &p)) { ++g_failed; return; }
        if (i & 1) find_mutexes(p.pid, mutexes);  // the others may be ended while they start
        Sleep(30 + any(120));
        u32 code = 0, t = GetTickCount();
        check("TerminateProcess", TerminateProcess(p.process, 0x1000 + i), GetLastError());
        u32 w = WaitForSingleObject(p.process, 10000);
        t = GetTickCount() - t;
        if (t > worst) worst = t;
        check("the process ends", w == 0, w);
        GetExitCodeProcess(p.process, &code);
        check("its exit code", code == 0x1000 + i, code);
        check("ending it again", !TerminateProcess(p.process, 1) && GetLastError() == 5, GetLastError());
        mutexes_back(mutexes);
        for (u32 k = 0; k < 32; ++k) {  // what it had is gone with it
            u16 n[40];
            name(n, 'm', p.pid, k / 16 * 256 + k % 16);
            HANDLE h = OpenMutexW(0x100000, 0, n);
            check("its objects are gone", !h, k);
            if (h) CloseHandle(h);
        }
        CloseHandle(p.process);
        CloseHandle(p.thread);
    }
    say("processes: %s\n", worst < 2000 ? "each ended within 2 s" : "SLOW");
    if (worst >= 2000) say("slowest %d ms\n", worst), ++g_failed;
}

static void end_threads(u32 rounds) {
    for (u32 i = 0; i < rounds; ++i) {
        // One that is ended in the loader's part of its start leaves the loader waiting for it, in Windows too.
        u32 begun = g_begun;
        HANDLE t = CreateThread(0, 0, busy, (void*)(u64)(2 + i % 4), 0, 0);
        while (g_begun == begun) Sleep(1);
        Sleep(any(20));
        TerminateThread(t, 7);
        u32 code = 0, w = WaitForSingleObject(t, 5000);
        check("the thread ends", w == 0, w);
        GetExitCodeThread(t, &code);
        check("the thread's exit code", code == 7, code);
        CloseHandle(t);
    }
    say("threads: done\n");
}

static void end_jobs(u32 rounds) {
    for (u32 i = 0; i < rounds; ++i) {
        HANDLE job = 0;
        i32 s = NtCreateJobObject(&job, 0x1F003F, 0);
        check("NtCreateJobObject", s == 0, s);
        STARTED p[3];
        for (int k = 0; k < 3; ++k) {
            if (!run(L"busy", &p[k])) { ++g_failed; return; }
            s = NtAssignProcessToJobObject(job, p[k].process);
            check("NtAssignProcessToJobObject", s == 0, s);
        }
        Sleep(50 + any(100));
        if (i & 1) {
            s = NtTerminateJobObject(job, 0x77);
            check("NtTerminateJobObject", s == 0, s);
        } else {  // or by closing it
            u8 limits[0x90] = {0};
            *(u32*)(limits + 0x10) = 0x2000;  // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            s = NtSetInformationJobObject(job, 9, limits, sizeof limits);
            check("NtSetInformationJobObject", s == 0, s);
            CloseHandle(job);
        }
        for (int k = 0; k < 3; ++k) {
            u32 w = WaitForSingleObject(p[k].process, 10000);
            check("the job's processes end", w == 0, w);
        }
        if (i & 1) {
            ACCOUNTING a = {0};
            NtQueryInformationJobObject(job, 1, &a, sizeof a, 0);
            check("none is left in the job", a.active == 0 && a.total == 3 && a.terminated == 3, a.active << 8 | a.terminated);
            CloseHandle(job);
        }
        for (int k = 0; k < 3; ++k) CloseHandle(p[k].process), CloseHandle(p[k].thread);
    }
    say("jobs: done\n");
}

static void keep_one(STARTED* p, HANDLE* mutexes) {
    if (!run(L"busy", p)) ExitProcess(1);
    find_mutexes(p->pid, mutexes);
    say("busy %d\n", p->pid / 8);  // its Linux process
}
static void keep(u32 seconds) {
    STARTED p[4];
    HANDLE mutexes[4][2];
    u32 ended = 0;
    for (int k = 0; k < 4; ++k) keep_one(&p[k], mutexes[k]);
    for (u32 end = GetTickCount() + seconds * 1000; (i32)(end - GetTickCount()) > 0; Sleep(5))
        for (int k = 0; k < 4; ++k)
            if (WaitForSingleObject(p[k].process, 0) == 0) {
                ++ended;
                mutexes_back(mutexes[k]);
                CloseHandle(p[k].process);
                CloseHandle(p[k].thread);
                keep_one(&p[k], mutexes[k]);
            }
    for (int k = 0; k < 4; ++k) TerminateProcess(p[k].process, 0);
    say("%d were killed\n", ended);
}

void start(void) {
    const u16* line = GetCommandLineW();
    GetModuleFileNameW(0, g_self, 260);
    if (has(line, " busy")) {
        CreateThread(0, 0, busy, (void*)1, 0, 0);
        busy(0);
    }
    if (has(line, " keep")) {
        keep(number(line, 10));
        ExitProcess(g_failed ? 1 : 0);
    }
    u32 rounds = number(line, 20);
    int all = !has(line, " threads") && !has(line, " jobs") && !has(line, " processes");
    if (all || has(line, " processes")) end_processes(rounds);
    if (all || has(line, " threads")) end_threads(rounds * 4);
    if (all || has(line, " jobs")) end_jobs(rounds / 5 + 1);
    say(g_failed ? "%d things failed\n" : "all right\n", g_failed);
    ExitProcess(g_failed ? 1 : 0);
}
