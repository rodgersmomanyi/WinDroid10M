// Memory that goes along with the messages of a port, as rpcrt4 sends every large answer. Whoever is done with it says
// so in one of several ways, and then it has to be gone: so much goes over here that the session could not hold it all.
// At the end a server ends a connection, on which a request has come that it has not received yet: it never sees it then.
// A client may say which account the server has to run as, when it connects and when it uses a connection again.
// What a server takes of a connection is numbered from 1 on, answers and the message that the client has gone too, and
// what is cancelled before it was taken has no number: rpcrt4 keeps a client's data until it has seen as many.
// Whoever cancels a request hears whether the server has seen it, and whether the answer is there.
// A service's process can be ended at any time: whoever waits for its answer hears of it, in whichever way it waits. Who
// does not wait in the call gets each request back that has no answer, once, with its own name for it: only that ends an
// asynchronous call of rpcrt4. After them the message that the port is closed. What went along with one is free again.
// The same for who is still connecting, whether the server has seen that or not.
// A server that waits at a completion port hears of a client that has gone also when that was in its own process.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } ObjectAttributes;
typedef struct { u32 flags; u32 qos[3]; u64 max_message, bandwidth, pool, max_section, max_view, max_sections; u32 dup, pad; } PortAttributes;
typedef struct { u16 data, total, type, view; u64 pid, tid; u32 id, pad; u64 callback; u32 kind, n; } Message;
typedef struct { u32 allocated, valid, flags, pad; HANDLE section; u8* base; u64 size; } View;  // ALPC_MESSAGE_ATTRIBUTES with one of them

IMPORT i32 NtAlpcCreatePort(HANDLE*, ObjectAttributes*, PortAttributes*);
IMPORT i32 NtAlpcConnectPort(HANDLE*, String*, ObjectAttributes*, PortAttributes*, u32, void*, void*, u64*, void*, void*, i64*);
IMPORT i32 NtAlpcAcceptConnectPort(HANDLE*, HANDLE, u32, void*, PortAttributes*, void*, Message*, void*, u8);
IMPORT i32 NtAlpcSendWaitReceivePort(HANDLE, u32, Message*, void*, Message*, u64*, void*, i64*);
IMPORT i32 NtAlpcCreatePortSection(HANDLE, u32, HANDLE, u64, HANDLE*, u64*);
IMPORT i32 NtAlpcCreateSectionView(HANDLE, u32, void*);
IMPORT i32 NtAlpcDeleteSectionView(HANDLE, u32, void*);
IMPORT i32 NtAlpcDisconnectPort(HANDLE, u32);
IMPORT i32 NtAlpcCancelMessage(HANDLE, u32, void*);
IMPORT i32 NtAlpcQueryInformation(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtQueryInformationToken(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtClose(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void Sleep(u32);
IMPORT u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, void*, void*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT HANDLE CreateIoCompletionPort(HANDLE, HANDLE, u64, u32);
IMPORT int GetQueuedCompletionStatus(HANDLE, u32*, u64*, void**, u32);
IMPORT i32 NtAlpcSetInformation(HANDLE, u32, void*, u32);
IMPORT int CreatePipe(HANDLE*, HANDLE*, void*, u32);
IMPORT int PeekNamedPipe(HANDLE, void*, u32, u32*, u32*, u32*);
IMPORT u32 GetLastError(void);
IMPORT HANDLE CreateEventW(void*, i32, i32, const u16*);
IMPORT i32 SetEvent(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);

typedef struct { u32 allocated, valid; u64 port, message; u32 sequence, id, callback, pad; } Context;  // the same with another

enum { CONTEXT = 0x20000000, HANDLES = 0x10000000 };
enum { SIZE = 2 << 20, ROUNDS = 400, HEADER = 0x28, VIEW = 0x40000000 };
enum { SENT = 0x10000, REQUEST = 0x20000 };                      // no answer will come; one is waited for
enum { DONE_WITH_YOURS = 0x10000, MINE_GOES = 0x20000 };         // in a view's flags
enum { BY_FLAGS, BY_CALL, IN_REQUEST, NOT_WANTED, CLOSED, KINDS };

static u16 g_name[] = L"\\RPC Control\\pnt-port-test";
static HANDLE g_port, g_section;
static u32 g_wrong;

static void fail(const char* what, i32 status, u32 kind, u32 n) {
    if (++g_wrong <= 3) say("%s: %x (kind %d, round %d)\n", what, status, kind, n);
}

static Message message(u32 kind, u32 n) {
    Message m = {8, sizeof m};
    m.kind = kind, m.n = n;
    return m;
}

// A view with something in it.
static View make(HANDLE port, u32 kind, u32 n, u32 flags) {
    View v = {VIEW, VIEW, 0, 0, g_section, 0, SIZE};
    i32 s = NtAlpcCreateSectionView(port, 0, &v.flags);
    if (s < 0) fail("no view", s, kind, n);
    else *(u32*)v.base = n, *(u32*)(v.base + SIZE - 4) = ~n;
    v.flags = flags;
    return v;
}

static void look(const View* v, u32 kind, u32 n) {
    if (!(v->valid & VIEW) || v->size != SIZE) fail("came without its view", (i32)v->valid, kind, n);
    else if (*(u32*)v->base != n || *(u32*)(v->base + SIZE - 4) != ~n) fail("the view has something else in it", (i32) * (u32*)v->base, kind, n);
}

static u32 serve(void* unused) {
    (void)unused;
    for (;;) {
        union { Message m; u8 room[0x200]; } in;
        View got = {VIEW};
        u64 size = sizeof in;
        i32 s = NtAlpcSendWaitReceivePort(g_port, 0, 0, 0, &in.m, &size, &got, 0);
        if (s) { fail("the server receives", s, 0, 0); return 1; }
        u32 type = in.m.type & 0xFF;
        if (type == 10) {  // LPC_CONNECTION_REQUEST
            HANDLE there;
            if ((s = NtAlpcAcceptConnectPort(&there, g_port, 0, 0, 0, 0, &in.m, 0, 1)) < 0) fail("accept", s, 0, 0);
            continue;
        }
        if (type != 1) continue;  // LPC_REQUEST; else that a client has gone, or is done with a view
        Message out = message(in.m.kind, in.m.n);
        out.id = in.m.id;
        View v = {VIEW, VIEW, DONE_WITH_YOURS};
        if (in.m.kind == IN_REQUEST) look(&got, in.m.kind, in.m.n);
        else v = make(g_port, in.m.kind, in.m.n, in.m.kind == BY_CALL ? 0 : MINE_GOES);
        if ((s = NtAlpcSendWaitReceivePort(g_port, SENT, &out, &v, 0, 0, 0, 0)) < 0) fail("answer", s, in.m.kind, in.m.n);
        if (in.m.kind == BY_CALL && (s = NtAlpcDeleteSectionView(g_port, 0, v.base)) < 0) fail("the server's view", s, in.m.kind, in.m.n);
    }
}

static HANDLE connect_to(u16* to, u16 bytes) {
    HANDLE port = 0;
    String name = {bytes - 2, bytes, to};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    i32 s = NtAlpcConnectPort(&port, &name, 0, &a, REQUEST, 0, 0, 0, 0, 0, 0);
    if (s) fail("connect", s, 0, 0);
    return port;
}

static HANDLE connect(void) { return connect_to(g_name, sizeof g_name); }

static u16 g_other[] = L"\\RPC Control\\pnt-port-test-2";
static u32 one_request(void* result) {
    HANDLE port = connect_to(g_other, sizeof g_other);
    Message m = message(0, 0);
    union { Message m; u8 room[0x200]; } in;
    u64 size = sizeof in;
    *(i32*)result = NtAlpcSendWaitReceivePort(port, REQUEST, &m, 0, &in.m, &size, 0, 0);
    return 0;
}

static void not_received(HANDLE port) {
    for (int i = 0; i < 20; ++i) {
        union { Message m; u8 room[0x200]; } in = {{0}};
        HANDLE client, there = 0;
        i32 result = 0;
        i64 soon = -2000000;
        u64 size = sizeof in;
        client = CreateThread(0, 0, one_request, &result, 0, 0);
        i32 s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, 0);
        if (!s) s = NtAlpcAcceptConnectPort(&there, port, 0, 0, 0, 0, &in.m, 0, 1);
        if (s) { fail("the other connection", s, 0, i); return; }
        Sleep(20);  // by now the request is there
        NtAlpcDisconnectPort(there, 0);
        if (WaitForSingleObject(client, 5000)) fail("the client still waits", 0, 0, i);
        if (result != (i32)0xC0000037) fail("the client hears", result, 0, i);
        size = sizeof in;
        s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, &soon);
        if (s != 0x102) fail("the server receives", s ? s : in.m.type, 0, i);
        NtClose(there);
    }
}

static u16 g_third[] = L"\\RPC Control\\pnt-port-test-3";
static u32 three_and_gone(void* unused) {
    (void)unused;
    HANDLE port = connect_to(g_third, sizeof g_third);
    for (u32 n = 1; n <= 4; ++n) {
        Message m = message(0, n);
        Context sent = {CONTEXT, CONTEXT};
        NtAlpcSendWaitReceivePort(port, 0, &m, &sent, 0, 0, 0, 0);
        if (n == 2 && NtAlpcCancelMessage(port, 0, &sent.port)) fail("cancel", 0, 0, n);
    }
    union { Message m; u8 room[0x200]; } in;
    u64 size = sizeof in;
    Message m = message(0, 5);
    i32 s = NtAlpcSendWaitReceivePort(port, REQUEST, &m, 0, &in.m, &size, 0, 0);
    if (s) fail("the last request", s, 0, 0);
    NtClose(port);
    return 0;
}

static void numbers(HANDLE port) {
    HANDLE there = 0;
    say("numbers:");
    for (;;) {
        union { Message m; u8 room[0x200]; } in;
        Context got = {CONTEXT};
        u64 size = sizeof in;
        i64 soon = -50000000;
        i32 s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, &got, &soon);
        if (s) { fail("the server receives", s, 0, 0); break; }
        if ((in.m.type & 0xFF) == 10) {
            NtAlpcAcceptConnectPort(&there, port, 0, 0, 0, (void*)0x1234, &in.m, 0, 1);
            Sleep(100);  // by now one is cancelled
            continue;
        }
        say(" %d is %d%s", in.m.type & 0xFF, got.sequence, got.port == 0x1234 ? "" : " (whose?)");
        if ((in.m.type & 0xFF) == 5) break;  // LPC_PORT_CLOSED
        if (in.m.n != 5) continue;
        Message out = message(0, 5);
        out.id = in.m.id;
        NtAlpcSendWaitReceivePort(port, SENT, &out, 0, 0, 0, 0, 0);
    }
    say("\n");
    NtClose(there);
}

static u16 g_fourth[] = L"\\RPC Control\\pnt-port-test-4";
static HANDLE g_step[2];
static u32 cancels(void* unused) {
    (void)unused;
    static const char* const when[] = {"nobody has seen it", "the server has it", "the answer is there"};
    HANDLE port = connect_to(g_fourth, sizeof g_fourth);
    for (u32 n = 0; n < 3; ++n) {
        Message m = message(0, n);
        Context sent = {CONTEXT, CONTEXT};
        NtAlpcSendWaitReceivePort(port, 0, &m, &sent, 0, 0, 0, 0);
        SetEvent(g_step[0]);
        WaitForSingleObject(g_step[1], 5000);
        i32 s = NtAlpcCancelMessage(port, 0, &sent.port), twice = NtAlpcCancelMessage(port, 0, &sent.port);
        union { Message m; u8 room[0x200]; } in;
        u64 size = sizeof in;
        i64 now = 0;
        i32 got = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, &now);
        say("cancelled when %s: %x, again: %x; the client receives: %x\n", when[n], s, twice, got);
        SetEvent(g_step[0]);
        WaitForSingleObject(g_step[1], 5000);
    }
    NtClose(port);
    return 0;
}

// Whoever cancels a request hears how far it is: rpcrt4 ends the program for any status that it does not know, and when it
// is told that an answer waits and there is none.
static void cancelled(HANDLE port) {
    HANDLE there = 0;
    g_step[0] = CreateEventW(0, 0, 0, 0), g_step[1] = CreateEventW(0, 0, 0, 0);
    HANDLE client = CreateThread(0, 0, cancels, 0, 0, 0);
    union { Message m; u8 room[0x200]; } in;
    u64 size = sizeof in;
    i32 s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, 0);
    if (!s) s = NtAlpcAcceptConnectPort(&there, port, 0, 0, 0, 0, &in.m, 0, 1);
    if (s) say("the server: %x\n", s);
    for (u32 n = 0; n < 3; ++n) {
        WaitForSingleObject(g_step[0], 5000);
        if (n) {
            i64 soon = -50000000;
            size = sizeof in;
            s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, &soon);
            if (s || in.m.n != n) say("the server receives: %x, number %d\n", s, in.m.n);
        }
        Message out = message(0, n);
        out.id = in.m.id;
        if (n == 2 && (s = NtAlpcSendWaitReceivePort(port, SENT, &out, 0, 0, 0, 0, 0))) say("the server answers: %x\n", s);
        SetEvent(g_step[1]);
        WaitForSingleObject(g_step[0], 5000);
        SetEvent(g_step[1]);
    }
    WaitForSingleObject(client, 5000);
    NtClose(there);
}

// The server is a process of its own. It takes three requests, never answers, and then takes nothing any more.
static u16 g_fifth[] = L"\\RPC Control\\pnt-port-test-5", g_taken[] = L"pnt-port-test-5";
// Here it takes two requests to connect and does nothing with them.
static u16 g_sixth[] = L"\\RPC Control\\pnt-port-test-6";
static void silent_server(void) {
    String name = {sizeof g_fifth - 2, sizeof g_fifth, g_fifth};
    ObjectAttributes o = {sizeof o, 0, &name, 0x40};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    HANDLE port, there;
    i32 s = NtAlpcCreatePort(&port, &o, &a);
    for (int requests = 0; !s && requests < 3;) {
        union { Message m; u8 room[0x200]; } in;
        u64 size = sizeof in;
        s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, 0);
        if (!s && (in.m.type & 0xFF) == 10) s = NtAlpcAcceptConnectPort(&there, port, 0, 0, 0, 0, &in.m, 0, 1);
        else requests += (in.m.type & 0xFF) == 1;
    }
    if (s) ExitProcess(s);
    String name2 = {sizeof g_sixth - 2, sizeof g_sixth, g_sixth};
    o.name = &name2;
    s = NtAlpcCreatePort(&port, &o, &a);
    SetEvent(CreateEventW(0, 0, 0, g_taken));
    for (int n = 0; !s && n < 2; ++n) {
        union { Message m; u8 room[0x200]; } in;
        u64 size = sizeof in;
        s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, 0);
    }
    SetEvent(CreateEventW(0, 0, 0, g_taken));
    Sleep(30000);
    ExitProcess(0);
}

static u32 calls(void* result) {
    HANDLE port = connect_to(g_fifth, sizeof g_fifth);
    Message m = message(0, 0);
    union { Message m; u8 room[0x200]; } in;
    u64 size = sizeof in;
    *(i32*)result = 1;
    *(i32*)result = NtAlpcSendWaitReceivePort(port, REQUEST, &m, 0, &in.m, &size, 0, 0);
    return 0;
}

static u32 connects(void* result) {
    HANDLE port;
    String name = {sizeof g_sixth - 2, sizeof g_sixth, g_sixth};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    *(i32*)result = NtAlpcConnectPort(&port, &name, 0, &a, REQUEST, 0, 0, 0, 0, 0, 0);
    return 0;
}

static void server_is_ended(void) {
    u16 path[260], line[] = L"port.exe server";
    struct { u32 size, pad; void* a[3]; u32 b[8]; u64 c[5]; } startup = {sizeof startup};
    struct { HANDLE process, thread; u32 pid, tid; } server;
    GetModuleFileNameW(0, path, 260);
    if (!CreateProcessW(path, line, 0, 0, 0, 0, 0, 0, &startup, &server)) { say("no server\n"); return; }
    // One waits in the call, one for a message, one at a completion port, as rpcrt4 does for a call that goes on by itself.
    HANDLE port[2] = {0}, queue = CreateIoCompletionPort((HANDLE)-1, 0, 0, 0);
    String name = {sizeof g_fifth - 2, sizeof g_fifth, g_fifth};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    for (int i = 0; i < 2; ++i) {
        i32 s = -1;
        for (int n = 0; s && n < 100; ++n)
            if ((s = NtAlpcConnectPort(&port[i], &name, 0, &a, REQUEST, 0, 0, 0, 0, 0, 0))) Sleep(50);
        if (s) say("connect: %x\n", s);
    }
    struct { u64 key; HANDLE port; } association = {7, queue};
    i32 s = NtAlpcSetInformation(port[1], 2, &association, sizeof association);
    if (s) say("the completion port: %x\n", s);
    i32 result = 0;
    HANDLE client = CreateThread(0, 0, calls, &result, 0, 0), taken = CreateEventW(0, 0, 0, g_taken);
    for (int i = 0; i < 2; ++i) {
        Message m = message(0, i);
        Context c = {CONTEXT, CONTEXT, 0, 0x100 + i};
        if ((s = NtAlpcSendWaitReceivePort(port[i], 0, &m, &c, 0, 0, 0, 0))) say("send: %x\n", s);
    }
    if (WaitForSingleObject(taken, 5000)) say("the server has not received them\n");
    // Two more that it does not receive, with memory and with one end of a pipe.
    HANDLE pipe[2], section = 0;
    u8* base[2];
    for (int i = 0; i < 2; ++i) {
        Message m = message(0, i);
        struct { u32 allocated, valid, view, pad; HANDLE section; u8* base; u64 size, port, message; u32 sequence[4], how, pad2; HANDLE handle; u32 type, access; } with = {
            VIEW | CONTEXT | HANDLES, VIEW | CONTEXT | HANDLES, 0, 0, 0, 0, SIZE, 0, 0x200 + i, {0}, 0x10000, 0, 0, 1, 0};
        CreatePipe(&pipe[i], &with.handle, 0, 0);
        u64 size;
        if ((s = NtAlpcCreatePortSection(port[i], 0, 0, SIZE, &section, &size)) < 0) say("section: %x\n", s);
        with.section = section;
        if ((s = NtAlpcCreateSectionView(port[i], 0, &with.view)) < 0) say("view: %x\n", s);
        base[i] = with.base;
        with.view = i ? MINE_GOES : 0;
        if ((s = NtAlpcSendWaitReceivePort(port[i], 0, &m, &with, 0, 0, 0, 0))) say("send: %x\n", s);
        NtClose(with.handle);
    }
    // And who connects: the first two are seen, the others are not. One of each two waits in the call.
    i32 connected[2] = {1, 1};
    HANDLE one[2], other[2];
    name.length = sizeof g_sixth - 2, name.size = sizeof g_sixth, name.text = g_sixth;
    for (int i = 0; i < 2; ++i) {
        one[i] = CreateThread(0, 0, connects, &connected[i], 0, 0);
        if ((s = NtAlpcConnectPort(&other[i], &name, 0, &a, 0, 0, 0, 0, 0, 0, 0))) say("connect: %x\n", s);
        if (!i && WaitForSingleObject(taken, 5000)) say("the server has not seen them\n");
    }
    while (result != 1) Sleep(10);
    Sleep(200);  // by now they wait
    TerminateProcess(server.process, 1);
    s = WaitForSingleObject(client, 5000);
    say("the server's process is ended: a call ends with %x\n", s ? s : result);
    for (int i = 0; i < 2; ++i) {
        say(i ? "told by a completion port:" : "who waits for a message:");
        for (int n = 0; n < 4; ++n) {
            union { Message m; u8 room[0x200]; } in = {{0}};
            Context c = {CONTEXT};
            u64 size = sizeof in, key = 0;
            i64 soon = n < 3 ? -50000000 : -2000000;
            u32 bytes;
            void* of;
            if (i && !GetQueuedCompletionStatus(queue, &bytes, &key, &of, n < 3 ? 5000 : 200)) { say(" not told"); break; }
            s = NtAlpcSendWaitReceivePort(port[i], 0, 0, 0, &in.m, &size, &c, &soon);
            if (s) { say(" %x", s); break; }
            say(" message %d with %d and %d bytes, number %d of %x;", in.m.type & 0xFF, in.m.data, in.m.total, c.sequence, (u32)c.message);
        }
        i32 view = NtAlpcDeleteSectionView(port[i], 0, base[i]);
        u32 there;
        say("\n  its memory: %s, the pipe: ", view < 0 ? "gone" : "still its own");
        if (PeekNamedPipe(pipe[i], 0, 0, 0, &there, 0)) say("OPEN\n");
        else say("ended, %d\n", GetLastError());
    }
    for (int i = 0; i < 2; ++i) {
        union { Message m; u8 room[0x200]; } in = {{0}};
        Context c = {CONTEXT};
        u64 size = sizeof in;
        i64 soon = -30000000;
        s = WaitForSingleObject(one[i], 3000);
        say("who connects, %s: ", i ? "not seen" : "seen by the server");
        if (s) say("WAITS");
        else say("%x", connected[i]);
        s = NtAlpcSendWaitReceivePort(other[i], 0, 0, 0, &in.m, &size, &c, &soon);
        say(", without waiting: %x, message %d, number %d\n", s, in.m.type & 0xFF, c.sequence);
    }
}

static u16 g_seventh[] = L"\\RPC Control\\pnt-port-test-7";
static u32 comes_and_goes(void* unused) {
    (void)unused;
    HANDLE port = connect_to(g_seventh, sizeof g_seventh);
    Sleep(100);  // by now the server waits again
    NtClose(port);
    return 0;
}

static void goes_here(void) {
    String name = {sizeof g_seventh - 2, sizeof g_seventh, g_seventh};
    ObjectAttributes o = {sizeof o, 0, &name, 0x40};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    HANDLE port, there = 0, queue = CreateIoCompletionPort((HANDLE)-1, 0, 0, 0);
    struct { u64 key; HANDLE port; } association = {7, queue};
    i32 s = NtAlpcCreatePort(&port, &o, &a);
    if (!s) s = NtAlpcSetInformation(port, 2, &association, sizeof association);
    if (s) say("the server: %x\n", s);
    say("a client in the server's process:");
    for (int i = 0; i < 5; ++i) {
        CreateThread(0, 0, comes_and_goes, 0, 0, 0);
        for (int type = 0; type != 5;) {  // LPC_PORT_CLOSED
            union { Message m; u8 room[0x200]; } in;
            u64 size = sizeof in, key;
            i64 now = 0;
            u32 bytes;
            void* of;
            if (!GetQueuedCompletionStatus(queue, &bytes, &key, &of, 3000)) { say(" NOT TOLD\n"); return; }
            if ((s = NtAlpcSendWaitReceivePort(port, 0, 0, 0, &in.m, &size, 0, &now))) { say(" %x\n", s); return; }
            type = in.m.type & 0xFF;
            if (type == 10) NtAlpcAcceptConnectPort(&there, port, 0, 0, 0, 0, &in.m, 0, 1);
        }
        NtClose(there);
    }
    say(" the server is told that it has gone\n");
}

void start(void) {
    const u16* last_word = GetCommandLineW();
    while (*last_word) ++last_word;
    if (last_word[-1] == 'r') silent_server();
    static const char* const names[KINDS] = {"said with the next message", "said by a call", "sent with a request", "not asked for", "the port is closed"};
    String name = {sizeof g_name - 2, sizeof g_name, g_name};
    ObjectAttributes o = {sizeof o, 0, &name, 0x40};
    PortAttributes a = {0, {12, 2, 0x101}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    i32 s = NtAlpcCreatePort(&g_port, &o, &a);
    if (s) say("create: %x\n", s), ExitProcess(1);
    u64 size;
    if ((s = NtAlpcCreatePortSection(g_port, 0, 0, SIZE, &g_section, &size)) < 0) say("section: %x\n", s);
    CreateThread(0, 0, serve, 0, 0, 0);

    HANDLE port = connect();
    u8* last = 0;
    u32 bad = 0;
    for (u32 kind = 0; kind < KINDS; ++kind) {
        g_wrong = 0;
        for (u32 n = 0; n < ROUNDS && !g_wrong; ++n) {
            Message m = message(kind, n);
            union { Message m; u8 room[0x200]; } in;
            View got = {VIEW}, mine = {VIEW};
            if (kind == IN_REQUEST) mine = make(port, kind, n, MINE_GOES);
            size = sizeof in;
            if ((s = NtAlpcSendWaitReceivePort(port, REQUEST, &m, &mine, &in.m, &size, kind == NOT_WANTED ? 0 : &got, 0))) { fail("call", s, kind, n); break; }
            if (kind == BY_FLAGS || kind == BY_CALL || kind == CLOSED) look(&got, kind, n);
            if (kind == BY_FLAGS) {
                View done = {VIEW, VIEW, DONE_WITH_YOURS};
                if ((s = NtAlpcSendWaitReceivePort(port, 0, &in.m, &done, 0, 0, 0, 0))) fail("done with it", s, kind, n);
            }
            if (kind == BY_CALL) {
                if ((s = NtAlpcDeleteSectionView(port, 0, got.base))) fail("the client's view", s, kind, n);
                last = got.base;
            }
            // By now the server has given back its part, too, which is in this same process.
            if (kind == IN_REQUEST && !n && NtAlpcDeleteSectionView(port, 0, last) >= 0) fail("a view is given back twice", 0, kind, n);
            if (kind == CLOSED) NtClose(port), port = connect();
        }
        say("%s: %s\n", names[kind], g_wrong ? "WRONG" : "right");
        bad += g_wrong != 0;
    }
    HANDLE other = 0;
    String name2 = {sizeof g_other - 2, sizeof g_other, g_other};
    ObjectAttributes o2 = {sizeof o2, 0, &name2, 0x40};
    g_wrong = 0;
    if ((s = NtAlpcCreatePort(&other, &o2, &a))) fail("create", s, 0, 0);
    else not_received(other);
    say("the connection ends before the request is received: %s\n", g_wrong ? "WRONG" : "right");
    String name3 = {sizeof g_third - 2, sizeof g_third, g_third};
    ObjectAttributes o3 = {sizeof o3, 0, &name3, 0x40};
    if ((s = NtAlpcCreatePort(&other, &o3, &a))) fail("create", s, 0, 0);
    CreateThread(0, 0, three_and_gone, 0, 0, 0);
    numbers(other);
    String name4 = {sizeof g_fourth - 2, sizeof g_fourth, g_fourth};
    ObjectAttributes o4 = {sizeof o4, 0, &name4, 0x40};
    if ((s = NtAlpcCreatePort(&other, &o4, &a))) fail("create", s, 0, 0);
    cancelled(other);
    HANDLE again = 0;
    struct { u8* sid; u64 attributes; u8 room[68]; } user;
    u32 n;
    u8 service[12] = {1, 1, 0, 0, 0, 0, 0, 5, 20};  // S-1-5-20
    NtQueryInformationToken((HANDLE)-4, 1, &user, sizeof user, &n);
    say("the server's account, for a connection: %x, S-1-5-20: %x\n", NtAlpcQueryInformation(port, 3, user.sid, 8 + 4 * user.sid[1], 0),
        NtAlpcQueryInformation(port, 3, service, sizeof service, 0));
    s = NtAlpcConnectPort(&again, &name, 0, &a, SENT | REQUEST, service, 0, 0, 0, 0, 0);
    say("when it connects, S-1-5-20: %x, no port: %d\n", s, !again);
    server_is_ended();
    goes_here();
    ExitProcess(bad || g_wrong);
}
