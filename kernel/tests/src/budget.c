// The number of processes is limited (src/budget.cpp): before one too many the app that was suspended the longest time ago ends,
// but not one of whose package something runs. Without such an app a few more start, one more after a while, then none. run.sh
// sets POCKETNT_PROCESSES to 8. The host is one of them, this program is not.
// With "keep": no limit for the processes, but of the suspended apps two stay (POCKETNT_SUSPENDED).
// With "memory": no limit and no cap; what the phone says about its memory is in a file that this program writes (POCKETNT_MEMINFO).
// With "front": the app that was in front last, and may wait for what the one in front now brings it, ends after all others,
// and only before a start would be refused.
// With "wait": a start waits for a place; a helper that is idle ends for it; one of Windows' own tasks gets no place that
// another may need.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u32 what; u8 freeze, swap; u16 reserved; u64 filter; } FREEZE;
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int CreateProcessAsUserW(HANDLE, const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT u32 GetTickCount(void);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT u32 SetFilePointer(HANDLE, i32, i32*, u32);
IMPORT int CopyFileW(const u16*, const u16*, int);
IMPORT int DeleteFileW(const u16*);
IMPORT i32 NtCreateJobObject(HANDLE*, u32, void*);
IMPORT i32 NtAssignProcessToJobObject(HANDLE, HANDLE);
IMPORT i32 NtSetInformationJobObject(HANDLE, u32, void*, u32);
IMPORT i32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, void*, u32, void*, u32, HANDLE*);

typedef struct { HANDLE job; STARTED p[2]; const char* name; } App;
static int inherit;  // the handles that can be
static const u16* other;  // the program to start in place of this one

static int start_child(STARTED* p, const u16* what, HANDLE token) {
    u16 self[260], line[300];
    STARTUP s = {sizeof s};
    int n = 0;
    GetModuleFileNameW(0, self, 260);
    for (int i = 0; other && (self[i] = other[i]); ++i) {}
    for (const u16* c = self; *c; ++c) line[n++] = *c;
    for (const u16* c = what; *c; ++c) line[n++] = *c;
    line[n] = 0;
    return token ? CreateProcessAsUserW(token, self, line, 0, 0, 0, 0, 0, L"C:\\", &s, p) : CreateProcessW(self, line, 0, 0, inherit, 0, 0, 0, &s, p);
}
static App start_app(const char* name, int processes, const u16* what, HANDLE token) {
    App a = {0};
    a.name = name;
    NtCreateJobObject(&a.job, 0x1F003F, 0);
    for (int i = 0; i < processes; ++i) {
        if (!start_child(&a.p[i], what, token)) {
            say("%s does not start: error %d\n", name, GetLastError());
            continue;
        }
        NtAssignProcessToJobObject(a.job, a.p[i].process);
    }
    return a;
}
static void freeze(App* a, int on) {
    FREEZE f = {1, (u8)on, 0, 0, 0};
    i32 s = NtSetInformationJobObject(a->job, 18, &f, sizeof f);
    if (s) say("%s cannot be suspended: %x\n", a->name, s);
    Sleep(20);  // so that the order is certain
}
static void in_front(App* a, int on) {  // as Windows does it: 90 % of the processors
    u32 rate[2] = {on ? 1 : 0, on ? 9000 : 0};
    i32 s = NtSetInformationJobObject(a->job, 15, rate, sizeof rate);
    if (s) say("the share of %s: %x\n", a->name, s);
    Sleep(20);
}
static void look(const char* when, App* all, int n) {
    say("%s:", when);
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < 2 && all[i].p[k].process; ++k) {
            u32 code = 0;
            if (WaitForSingleObject(all[i].p[k].process, 0) == 0) {
                GetExitCodeProcess(all[i].p[k].process, &code);
                say(" %s ended with %x", all[i].name, code);
            }
        }
    say("\n");
}

// In the app two processes stand in front of the kernel for Android to end; here it is one, which run.sh ends after a while.
static void canary(void) {
    App all[5];
    for (int i = 0; i < 5; ++i) all[i] = start_app(i == 1 ? "the second" : i == 3 ? "the fourth" : "another", 1, L" sleep", 0);
    freeze(&all[3], 1), freeze(&all[1], 1);
    look("before", all, 5);
    say("waiting: %x\n", WaitForSingleObject(all[3].p[0].process, 20000));
    Sleep(2500);
    look("after", all, 5);
    for (int i = 0; i < 5; ++i) TerminateProcess(all[i].p[0].process, 0);
    ExitProcess(0);
}

static HANDLE app_container(void) {
    static u32 package[10] = {0x00000801, 0x0F000000, 2, 1, 2, 3, 4, 5, 6, 7};  // S-1-15-2-1-2-3-4-5-6-7
    HANDLE own, box = 0;
    OpenProcessToken((HANDLE)-1, 0x2000000, &own);
    say("a token for an app container: %x\n", NtCreateLowBoxToken(&box, own, 0x2000000, 0, package, 0, 0, 0, 0));
    return box;
}

// Two suspended apps stay.
static void keep(void) {
    static const u16 host[] = L"C:\\t\\backgroundTaskHost.exe";
    const u32 looked = 2500;  // the kernel looks once a second, and for those that are suspended for one
    u16 self[260];
    GetModuleFileNameW(0, self, 260);
    say("a host of background tasks: %d\n", CopyFileW(self, host, 0));
    HANDLE box = app_container();
    enum { Paused, Task, Host, Older, Two, Newer, Newest, Awake, N };
    App all[N];
    all[Paused] = start_app("the one with a task", 1, L" sleep", box);
    all[Task] = start_app("the task", 1, L" sleep", box);
    other = host;
    all[Host] = start_app("the host of tasks", 1, L" sleep", 0);
    other = 0;
    all[Older] = start_app("the older", 1, L" sleep", 0);
    all[Two] = start_app("the one of two", 2, L" sleep", 0);
    all[Newer] = start_app("the newer", 1, L" sleep", 0);
    all[Newest] = start_app("the newest", 1, L" sleep", 0);
    all[Awake] = start_app("the one awake", 1, L" sleep", 0);
    freeze(&all[Host], 1), freeze(&all[Paused], 1), freeze(&all[Older], 1), freeze(&all[Two], 1);
    Sleep(looked);
    look("two are suspended, a host of tasks, and one whose task runs", all, N);
    freeze(&all[Newer], 1);
    Sleep(looked);
    look("a third", all, N);
    freeze(&all[Two], 0), freeze(&all[Newest], 1);
    Sleep(looked);
    look("one goes on, another is suspended", all, N);
    freeze(&all[Two], 1);
    Sleep(looked);
    look("it is suspended again", all, N);
    TerminateProcess(all[Task].p[0].process, 5);
    Sleep(looked);
    look("the task has ended", all, N);
    for (int i = 0; i < N; ++i)
        for (int k = 0; k < 2; ++k)
            if (all[i].p[k].process) TerminateProcess(all[i].p[k].process, 0), WaitForSingleObject(all[i].p[k].process, 5000);
    DeleteFileW(host);
    ExitProcess(0);
}

// All suspended apps stay until less than a tenth of the phone's memory is left (at least 512 MB, at most 1.5 GB), or less than
// a third and less than a fifth of the swap. Then the one suspended the longest goes, and the next one 3 s later if it is still
// so; never the one that was in front last.
static void phone_has_swap(u32 total, u32 available, u32 swap, u32 swap_free) {  // in MB. Always as many characters, so that nobody reads half of it
    static HANDLE file;
    static const char form[] = "MemTotal:       ????????? kB\nMemFree:            10240 kB\nMemAvailable:   ????????? kB\n"
                               "SwapCached:             0 kB\nSwapTotal:      ????????? kB\nSwapFree:       ????????? kB\n";
    char text[sizeof form];
    u32 of[4] = {total * 1024, available * 1024, swap * 1024, swap_free * 1024}, done;
    if (!file) file = CreateFileW(L"C:\\t\\meminfo.txt", 0x40000000, 7, 0, 2, 0, 0);
    memcpy(text, form, sizeof form);
    for (int i = sizeof form - 1, k = 3; k >= 0; --k) {
        while (text[i] != '?') --i;
        for (; text[i] == '?'; --i, of[k] /= 10) text[i] = (char)('0' + of[k] % 10);
    }
    SetFilePointer(file, 0, 0, 0);
    WriteFile(file, text, sizeof form - 1, &done, 0);
}
static void phone_has(u32 total, u32 available) { phone_has_swap(total, available, 0, 0); }
static void memory(void) {
    enum { Older, Two, Newer, Last, Awake, N };
    App all[N];
    phone_has(8000, 800);
    all[Older] = start_app("the older", 1, L" sleep", 0);
    all[Two] = start_app("the one of two", 2, L" sleep", 0);
    all[Newer] = start_app("the newer", 1, L" sleep", 0);
    all[Last] = start_app("the one in front last", 1, L" sleep", 0);
    all[Awake] = start_app("the one awake", 1, L" sleep", 0);
    in_front(&all[Last], 1), in_front(&all[Last], 0);
    freeze(&all[Last], 1), freeze(&all[Older], 1), freeze(&all[Two], 1), freeze(&all[Newer], 1);
    Sleep(2500);
    look("800 MB of 8000", all, N);
    phone_has(4000, 512), Sleep(1500);
    look("512 MB of 4000", all, N);
    phone_has(24000, 1536), Sleep(1500);
    look("1536 MB of 24000", all, N);
    phone_has_swap(9000, 2999, 4000, 800), Sleep(1500);
    look("800 MB of 4000 of the swap", all, N);
    phone_has_swap(9000, 3000, 4000, 10), Sleep(1500);
    look("10 MB of it, but 3000 MB of 9000", all, N);
    phone_has(8000, 799);
    say("799 MB of 8000: %x\n", WaitForSingleObject(all[Older].p[0].process, 5000));
    Sleep(1500);
    look("no other at once", all, N);
    say("it did not help: %x\n", WaitForSingleObject(all[Two].p[0].process, 5000));
    phone_has(8000, 800), Sleep(4500);
    look("it did", all, N);
    phone_has_swap(9000, 2999, 4000, 799);
    say("799 MB of 4000 of the swap, 2999 MB of 9000: %x\n", WaitForSingleObject(all[Newer].p[0].process, 5000));
    phone_has(4000, 511), Sleep(4500);
    look("nothing is left but who was in front last", all, N);
    for (int i = 0; i < N; ++i)
        for (int k = 0; k < 2; ++k)
            if (all[i].p[k].process) TerminateProcess(all[i].p[k].process, 0);
    ExitProcess(0);
}

static void front(void) {
    enum { Caller, Before, Never, Picker, Awake };
    App all[20];
    int n = 0;
    all[n++] = start_app("the caller", 1, L" sleep", 0);
    all[n++] = start_app("the one in front before", 1, L" sleep", 0);
    all[n++] = start_app("the one never in front", 1, L" sleep", 0);
    all[n++] = start_app("the picker", 1, L" sleep", 0);
    for (int i = 0; i < 3; ++i) all[n++] = start_app("one awake", 1, L" sleep", 0);
    in_front(&all[Before], 1), in_front(&all[Before], 0), in_front(&all[Caller], 1);
    in_front(&all[Picker], 1), in_front(&all[Caller], 0);
    freeze(&all[Caller], 1), freeze(&all[Before], 1), freeze(&all[Never], 1);
    Sleep(1000);
    look("8 run", all, n);
    all[n++] = start_app("the ninth", 1, L" sleep", 0);
    look("one more", all, n);
    all[n++] = start_app("the tenth", 1, L" sleep", 0);
    look("one more", all, n);
    for (int i = 0; i < 4; ++i) all[n++] = start_app("one over", 1, L" sleep", 0);
    look("four over the budget", all, n);
    all[n++] = start_app("the fifth over", 1, L" sleep", 0);
    look("one more", all, n);
    for (int i = 0; i < n; ++i) TerminateProcess(all[i].p[0].process, 0);
    ExitProcess(0);
}

static void waiting(void) {
    static const u16 task[] = L"C:\\t\\backgroundTaskHost.exe", helper[] = L"C:\\t\\smartscreen.exe";
    u16 self[260];
    App all[20];
    int n = 0;
    GetModuleFileNameW(0, self, 260);
    say("copies: %d %d\n", CopyFileW(self, task, 0), CopyFileW(self, helper, 0));
    for (int i = 0; i < 5; ++i) all[n++] = start_app("one awake", 1, L" sleep", 0);
    other = task;
    all[n++] = start_app("a task", 1, L" sleep", 0);
    look("7 run", all, n);
    all[n++] = start_app("another task", 1, L" sleep", 0);
    other = 0;
    all[n++] = start_app("another", 1, L" sleep", 0);
    other = helper;
    all[n++] = start_app("a helper", 1, L" sleep", 0);
    other = 0;
    for (int i = 0; i < 2; ++i) all[n++] = start_app("one over", 1, L" sleep", 0);
    look("11 run", all, n);
    all[n++] = start_app("the one that ends", 1, L" nap", 0);  // the last place, after 2 s
    u32 begin = GetTickCount();
    all[n++] = start_app("the one that waits", 1, L" sleep", 0);
    u32 ms = GetTickCount() - begin;
    say("it waited %s\n", ms < 1000 ? "not long enough" : ms < 5000 ? "until another ended" : "too long");
    look("12 run", all, n);
    TerminateProcess(all[n - 1].p[0].process, 0);
    Sleep(11000);  // until the helper has been idle for 10 s
    begin = GetTickCount();
    all[n++] = start_app("the next", 1, L" sleep", 0);
    say("no wait: %d\n", GetTickCount() - begin < 1500);
    look("a helper is idle", all, n);
    for (int i = 0; i < n; ++i)
        if (all[i].p[0].process) TerminateProcess(all[i].p[0].process, 0), WaitForSingleObject(all[i].p[0].process, 5000);
    say("deleted: %d %d\n", DeleteFileW(task), DeleteFileW(helper));
    ExitProcess(0);
}

void start(void) {
    for (const u16* c = GetCommandLineW(); *c; ++c) {
        if (c[0] != ' ') continue;
        if (c[1] == 's' && c[2] == 'l') Sleep(100000), ExitProcess(0);
        if (c[1] == 'n' && c[2] == 'a') Sleep(3000), ExitProcess(0);
        if (c[1] == 'c' && c[2] == 'a') canary();
        if (c[1] == 'k' && c[2] == 'e') keep();
        if (c[1] == 'm' && c[2] == 'e') memory();
        if (c[1] == 'f' && c[2] == 'r') front();
        if (c[1] == 'w' && c[2] == 'a') waiting();
    }
    HANDLE box = app_container();

    enum { Paused, Task, Two, Older, Newer, Awake };
    App all[20];
    int n = 0;
    all[n++] = start_app("the one with a task", 1, L" sleep", box);
    all[n++] = start_app("the task", 1, L" sleep", box);
    all[n++] = start_app("the one of two", 2, L" sleep", 0);
    all[n++] = start_app("the older", 1, L" sleep", 0);
    all[n++] = start_app("the newer", 1, L" sleep", 0);
    all[n++] = start_app("the one awake", 1, L" sleep", 0);
    freeze(&all[Paused], 1), freeze(&all[Two], 1), freeze(&all[Awake], 1), freeze(&all[Older], 1), freeze(&all[Newer], 1);
    freeze(&all[Awake], 0);
    Sleep(1000);  // one that was suspended just now is left alone
    look("8 run", all, n);
    all[n++] = start_app("the ninth", 1, L" sleep", 0);
    look("one more", all, n);
    all[n++] = start_app("the tenth", 1, L" sleep", 0);
    look("one more has a place", all, n);
    all[n++] = start_app("the eleventh", 1, L" sleep", 0);
    look("one more", all, n);
    all[n++] = start_app("the twelfth", 1, L" sleep", 0);
    look("one more", all, n);
    for (int i = 0; i < 4; ++i) all[n++] = start_app("one over", 1, L" sleep", 0);
    look("four over the budget", all, n);
    all[n++] = start_app("the fifth over", 1, L" sleep", 0);
    look("and no more", all, n);

    // What was to go along is given back: the job ends its member with its last handle.
    struct { u32 size; HANDLE root; void* name; u32 attributes; void *descriptor, *quality; } can = {48, 0, 0, 2 /*OBJ_INHERIT*/, 0, 0};
    HANDLE job = 0;
    NtCreateJobObject(&job, 0x1F003F, &can);
    u32 limits[36] = {0};  // JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    limits[4] = 0x2000;    // KILL_ON_JOB_CLOSE
    say("a job that ends its member: %x", NtSetInformationJobObject(job, 9, limits, sizeof limits));
    say(" %x\n", NtAssignProcessToJobObject(job, all[n - 2].p[0].process));
    inherit = 1;
    all[n++] = start_app("one that would inherit it", 1, L" sleep", 0);
    inherit = 0;
    CloseHandle(job);
    say("the member: %x\n", WaitForSingleObject(all[n - 3].p[0].process, 5000));

    TerminateProcess(all[Task].p[0].process, 5);
    WaitForSingleObject(all[Task].p[0].process, 5000);
    all[n++] = start_app("the last", 1, L" sleep", 0);
    say("the one whose task has ended goes: %x\n", WaitForSingleObject(all[Paused].p[0].process, 5000));
    look("at the end", all, n);
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < 2; ++k)
            if (all[i].p[k].process) TerminateProcess(all[i].p[k].process, 0);
    ExitProcess(0);
}
