// No wake-up is lost between two processes. A wake is only sent when somebody waits (src/ke.cpp, src/object.cpp,
// src/win32k/session.cpp), so each kind of wait goes back and forth here, many times: for events, for events and messages
// at once, for events with the thread pool, for requests to a port. Once with one thread on each side, where nothing else
// would wake up one that sleeps for good, and once with eight. At last with processes that end and start again all the
// time: a new one gets the place in the session of one that is still ending. A number behind the name: so many times more.
// link: kernelbase.dll ntdll.dll minuser.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } Started;
typedef struct { HANDLE window; u32 message; u64 wp; i64 lp; u32 time; i32 x, y; } Message;
typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } ObjectAttributes;
typedef struct { u32 flags; u32 qos[3]; u64 max_message, bandwidth, pool, max_section, max_view, max_sections; u32 dup, pad; } PortAttributes;
typedef struct { u16 data, total, type, view; u64 pid, tid; u32 id, pad; u64 callback; u32 kind, n; } PortMessage;

IMPORT i32 NtAlpcCreatePort(HANDLE*, ObjectAttributes*, PortAttributes*);
IMPORT i32 NtAlpcConnectPort(HANDLE*, String*, ObjectAttributes*, PortAttributes*, u32, void*, void*, u64*, void*, void*, i64*);
IMPORT i32 NtAlpcAcceptConnectPort(HANDLE*, HANDLE, u32, void*, PortAttributes*, void*, PortMessage*, void*, u8);
IMPORT i32 NtAlpcSendWaitReceivePort(HANDLE, u32, PortMessage*, void*, PortMessage*, u64*, void*, i64*);
IMPORT i32 NtClose(HANDLE);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, Started*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 GetCurrentThreadId(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT int ResetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u32 WaitForMultipleObjects(u32, const HANDLE*, int, u32);
IMPORT HANDLE CreateThreadpoolWait(void (*)(void*, void*, void*, u32), void*, void*);
IMPORT void SetThreadpoolWait(HANDLE, HANDLE, void*);
IMPORT u32 MsgWaitForMultipleObjectsEx(u32, const HANDLE*, u32, u32, u32);
IMPORT int PeekMessageW(Message*, HANDLE, u32, u32, u32);
IMPORT int PostThreadMessageW(u32, u32, u64, i64);

enum { EVENTS, MESSAGES, POOL, PORT, SHORT, KINDS };
enum { MANY = 8, PATIENCE = 10000, TOLD = 0x401, SENT = 0x10000, REQUEST = 0x20000 };
static const char* const kNames[KINDS] = {"events", "events and messages", "the thread pool", "a port", "processes that end"};
static const u32 kRounds[KINDS] = {2000, 1500, 1000, 2000, 25};  // for each thread; the last for each process
enum { PROCESSES = 30 };

static HANDLE g_there[MANY], g_back[MANY], g_post[MANY], g_pool[MANY], g_ready, g_port;
static u32 g_kind, g_threads, g_rounds, g_ids[MANY];
static volatile u32 g_done, g_lost;
static u16 g_name[] = L"\\RPC Control\\pnt-wakes-test";

static HANDLE event(char what, u32 i) {
    u16 name[] = L"pnt-wakes-??";
    name[10] = (u16)what, name[11] = (u16)('0' + i);
    return CreateEventW(0, 0, 0, name);
}
static void make_events(void) {
    for (u32 i = 0; i < MANY; ++i) g_there[i] = event('t', i), g_back[i] = event('b', i), g_post[i] = event('p', i);
    g_ready = event('r', 0);
}
static int wait(HANDLE h) {
    if (WaitForSingleObject(h, PATIENCE) == 0) return 1;
    __atomic_add_fetch(&g_lost, 1, __ATOMIC_SEQ_CST);
    return 0;
}

// The other process: gives everything back.
static u32 answer(void* arg) {
    u32 i = (u32)(u64)arg;
    while (WaitForSingleObject(g_there[i], 2 * PATIENCE) == 0) {
        SetEvent(g_back[i]);
        if (g_kind == MESSAGES) SetEvent(g_post[i]);
    }
    return 0;
}
static void answer_on_pool(void* a, void* i, void* w, u32 result) {
    (void)a, (void)result;
    SetThreadpoolWait(w, g_there[(u64)i], 0);
    SetEvent(g_back[(u64)i]);
}
static u32 serve(void* unused) {
    (void)unused;
    PortMessage out;
    int answers = 0;
    for (;;) {
        union { PortMessage m; u8 room[0x200]; } in;
        u64 size = sizeof in;
        if (NtAlpcSendWaitReceivePort(g_port, answers ? SENT : 0, answers ? &out : 0, 0, &in.m, &size, 0, 0)) return 1;
        u32 type = in.m.type & 0xFF;
        HANDLE there;
        if (type == 10) NtAlpcAcceptConnectPort(&there, g_port, 0, 0, 0, 0, &in.m, 0, 1);  // LPC_CONNECTION_REQUEST
        answers = type == 1;                                                                // LPC_REQUEST
        out = (PortMessage){8, sizeof out, .id = in.m.id, .n = in.m.n + 1};
    }
}
static void other_process(void) {
    make_events();
    if (g_kind == PORT) {
        String name = {sizeof g_name - 2, sizeof g_name, g_name};
        ObjectAttributes oa = {sizeof oa, 0, &name};
        PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000};
        i32 s = NtAlpcCreatePort(&g_port, &oa, &a);
        if (s) say("no port: %x\n", s);
    }
    HANDLE last = 0;
    for (u32 i = 0; i < g_threads; ++i) {
        if (g_kind == POOL) SetThreadpoolWait(g_pool[i] = CreateThreadpoolWait(answer_on_pool, (void*)(u64)i, 0), g_there[i], 0);
        else last = CreateThread(0, 0, g_kind == PORT ? serve : answer, (void*)(u64)i, 0, 0);
    }
    SetEvent(g_ready);
    if (g_kind == SHORT) {  // as many as are asked for, and it ends in the middle of the next wait
        for (u32 i = 0; i < g_rounds; ++i) {
            SetEvent(g_back[1]);
            if (WaitForSingleObject(g_there[1], PATIENCE)) ExitProcess(1);
        }
        ExitProcess(0);
    }
    WaitForSingleObject(last ? last : CreateEventW(0, 0, 0, 0), 0xFFFFFFFF);
}

// This one: asks.
static u32 post(void* arg) {
    u32 i = (u32)(u64)arg;
    while (WaitForSingleObject(g_post[i], 2 * PATIENCE) == 0) PostThreadMessageW(g_ids[i], TOLD, 0, 0);
    return 0;
}
static int both(u32 i) {
    for (int answered = 0, told = 0; !answered || !told;) {
        u32 r = MsgWaitForMultipleObjectsEx(answered ? 0 : 1, &g_back[i], PATIENCE, 0x4FF, 4);  // QS_ALLINPUT, MWMO_INPUTAVAILABLE
        if (r == 0x102) { __atomic_add_fetch(&g_lost, 1, __ATOMIC_SEQ_CST); return 0; }
        if (r == 0 && !answered) { answered = 1; continue; }
        for (Message m; PeekMessageW(&m, 0, 0, 0, 1);) told |= m.message == TOLD;
    }
    return 1;
}
static u32 ask(void* arg) {
    u32 i = (u32)(u64)arg, n = 0;
    HANDLE port = 0;
    if (g_kind == MESSAGES) {
        Message m;
        g_ids[i] = GetCurrentThreadId();
        PeekMessageW(&m, 0, 0, 0, 0);
        CreateThread(0, 0, post, arg, 0, 0);
    }
    if (g_kind == PORT) {
        String name = {sizeof g_name - 2, sizeof g_name, g_name};
        PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000};
        i32 s = NtAlpcConnectPort(&port, &name, 0, &a, REQUEST, 0, 0, 0, 0, 0, 0);
        if (s) { say("connect: %x\n", s); return 1; }
    }
    for (; n < g_rounds; ++n) {
        if (g_kind == PORT) {
            PortMessage m = {8, sizeof m, .n = n};
            union { PortMessage m; u8 room[0x200]; } in;
            u64 size = sizeof in;
            i64 patience = -10000ll * PATIENCE;
            if (NtAlpcSendWaitReceivePort(port, REQUEST, &m, 0, &in.m, &size, 0, &patience) || in.m.n != n + 1) {
                __atomic_add_fetch(&g_lost, 1, __ATOMIC_SEQ_CST);
                break;
            }
            continue;
        }
        SetEvent(g_there[i]);
        if (g_kind == MESSAGES ? !both(i) : !wait(g_back[i])) break;
    }
    __atomic_add_fetch(&g_done, n, __ATOMIC_SEQ_CST);
    if (port) NtClose(port);
    return 0;
}

static HANDLE other(u32 kind, u32 threads, u32 rounds) {
    u16 self[260], line[] = L"wakes other ? ? ??????";
    Startup s = {sizeof s};
    Started p;
    GetModuleFileNameW(0, self, 260);
    line[12] = (u16)('0' + kind), line[14] = (u16)('0' + threads);
    for (int i = 21; i >= 16; --i, rounds /= 10) line[i] = (u16)('0' + rounds % 10);
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) { say("no other process: %d\n", GetLastError()); ExitProcess(1); }
    CloseHandle(p.thread);
    return p.process;
}

static void back_and_forth(u32 kind, u32 threads, u32 times) {
    g_kind = kind, g_threads = threads, g_rounds = kRounds[kind] * times, g_done = g_lost = 0;
    HANDLE process = other(kind, threads, g_rounds), t[MANY];
    u32 from = GetTickCount();
    if (!wait(g_ready)) say("the other process does not start\n");
    for (u32 i = 0; i < threads; ++i) t[i] = CreateThread(0, 0, ask, (void*)(u64)i, 0, 0);
    WaitForMultipleObjects(threads, t, 1, 0xFFFFFFFF);
    say("%s, %d at a time: %d of %d, %d lost, %d ms\n", kNames[kind], threads, g_done, threads * g_rounds, g_lost, GetTickCount() - from);
    TerminateProcess(process, 0);
    WaitForSingleObject(process, PATIENCE);
    CloseHandle(process);
    for (u32 i = 0; i < MANY; ++i) ResetEvent(g_there[i]), ResetEvent(g_back[i]), ResetEvent(g_post[i]);
}

// Each new one is started while the one before is on its way out.
static void short_ones(u32 times) {
    u32 from = GetTickCount(), rounds = kRounds[SHORT], processes = PROCESSES * times, done = 0, lost = 0;
    g_lost = 0;
    for (u32 p = 0; p < processes; ++p) {
        CloseHandle(other(SHORT, 0, rounds));
        for (u32 i = 0; i < rounds; ++i) {
            if (!wait(g_back[1])) break;
            ++done;
            SetEvent(g_there[1]);
        }
        if (g_lost != lost) {  // it hears nothing any more: it gives up by itself
            lost = g_lost;
            ResetEvent(g_there[1]), ResetEvent(g_back[1]);
        }
    }
    say("%s, %d of them: %d of %d, %d lost, %d ms\n", kNames[SHORT], processes, done, processes * rounds, g_lost, GetTickCount() - from);
}

void start(void) {
    const u16 *c = GetCommandLineW(), *at = c;
    for (; *c; ++c)
        if (c[0] == ' ' && c[1]) at = c + 1;
    if (c - at == 6 && at[-3] == ' ') {  // "other KIND THREADS ROUNDS"
        g_kind = at[-4] - '0', g_threads = at[-2] - '0';
        for (; *at; ++at) g_rounds = g_rounds * 10 + (*at - '0');
        other_process();
        ExitProcess(0);
    }
    u32 times = 0;
    if (at != GetCommandLineW())
        for (; *at >= '0' && *at <= '9'; ++at) times = times * 10 + (*at - '0');
    if (!times) times = 1;
    make_events();
    for (u32 kind = 0; kind < SHORT; ++kind) back_and_forth(kind, 1, times), back_and_forth(kind, MANY, times);
    short_ones(times);
    ExitProcess(0);
}
