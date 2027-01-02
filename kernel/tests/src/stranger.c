// Sockets that another device tries to reach (stranger.sh, src/nt/netguard.cpp). They wait at fixed ports; the other
// device is at 192.0.2.2. What came in is said at the end, in the order of the sockets.
// link: kernelbase.dll ws2_32.dll
#include "sockets.h"

#define OTHER IP(192, 0, 2, 2)
IMPORT u16* GetCommandLineW(void);
enum { SECONDS = 12, WAITING = 5 };

static SOCKET waiting(int family, int type, u16 port) {
    SOCKET s = socket(family, type, 0);
    int off = 0;
    Address a4 = {V4, swap(port)};
    Address6 a6 = {V6, swap(port)};
    if (family == V6) setsockopt(s, 41, 27, (char*)&off, 4);  // IPV6_V6ONLY: IPv4 as well
    if (family == V6 ? bind(s, &a6, sizeof a6) : bind(s, &a4, sizeof a4)) say("bind to port %d: error %d\n", port, WSAGetLastError());
    if (type == STREAM && listen(s, 4)) say("listen at port %d: error %d\n", port, WSAGetLastError());
    return s;
}

// A network with IPv6 addresses and no way out for them: which address of a name Windows would try first (src/nt/addrsort.cpp).
static void first(const char* when, const Address6* v6, const Address* v4) {
    struct { u32 count; struct { const void* address; i32 length; } a[2]; } list = {2, {{v4, sizeof *v4}, {v6, sizeof *v6}}};
    u32 n = 0;
    SOCKET s = socket(V6, DATAGRAM, 0);
    const int r = WSAIoctl(s, 0xC8000019, &list, sizeof list, &list, sizeof list, &n, 0, 0);
    say("%s: %d, first %s\n", when, r, list.a[0].address == v6 ? "IPv6" : "IPv4");
    closesocket(s);
}
static void silent(void) {
    Address v4 = {V4, swap(6000), OTHER};
    Address6 dead = {V6, swap(6000)}, there = {V6, swap(6000)};
    static const u8 net[] = {0x20, 1, 0x0D, 0xB8};
    for (int i = 0; i < 4; ++i) dead.ip[i] = there.ip[i] = net[i];
    dead.ip[4] = 0xDE, dead.ip[5] = 0xAD, dead.ip[15] = 1, there.ip[15] = 2;
    first("a name with both addresses", &dead, &v4);
    SOCKET s = socket(V6, STREAM, 0);
    const u32 from = GetTickCount();
    const int r = connect(s, &dead, sizeof dead), error = r ? WSAGetLastError() : 0;
    const u32 took = GetTickCount() - from;
    say("a connection over IPv6 without an answer: error %d, %s\n", error, took < 10000 ? "too soon" : took < 25000 ? "as late as in Windows" : "too late");
    closesocket(s);
    first("after that", &dead, &v4);
    s = socket(V6, STREAM, 0);
    say("one to the other device: %s\n", connect(s, &there, sizeof there) == 0 ? "made" : "refused");
    closesocket(s);
    first("after that", &dead, &v4);
}

void start(void) {
    static u8 data[1024];
    static char got[WAITING][200];
    static const char* const names[WAITING] = {"connections, IPv4", "connections, IPv6", "datagrams, IPv4", "datagrams, IPv6", "datagrams at a socket that has asked port 5000"};
    WSAStartup(0x202, data);
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    if (line[-1] == '6') silent(), ExitProcess(0);
    SOCKET s[WAITING] = {waiting(V4, STREAM, 4000), waiting(V6, STREAM, 4001), waiting(V4, DATAGRAM, 4002), waiting(V6, DATAGRAM, 4003), waiting(V4, DATAGRAM, 4004)};
    Address other = {V4, swap(5000), OTHER};
    if (sendto(s[4], "question", 8, 0, &other, sizeof other) != 8) say("sendto: error %d\n", WSAGetLastError());
    // Outwards everything is allowed.
    SOCKET out = socket(V4, STREAM, 0);
    other.port = swap(6000);
    say("a connection to the other device: %s\n", connect(out, &other, sizeof other) == 0 ? "made" : "refused");
    // From here the first two take connections.
    for (int i = 0; i < 2; ++i) {
        SOCKET c = socket(V4, STREAM, 0);
        Address a = {V4, swap((u16)(4000 + i)), IP(127, 0, 0, 1)};
        const int r = connect(c, &a, sizeof a);
        say("one from this device to port %d: %s\n", 4000 + i, r == 0 && readable(s[i], 900) ? "arrives" : "refused");
        closesocket(accept(s[i], 0, 0)), closesocket(c);
    }
    const u32 end = GetTickCount() + SECONDS * 1000;
    while ((i32)(end - GetTickCount()) > 0) {
        Set r = {0};
        for (int i = 0; i < WAITING; ++i) r.s[r.count++] = s[i];
        Time t = {0, 200000};
        if (select(0, &r, 0, 0, &t) <= 0) continue;
        for (int i = 0; i < WAITING; ++i) {
            for (u32 k = 0; k < r.count; ++k) {
                if (r.s[k] != s[i]) continue;
                char b[32] = {0}, *to = got[i];
                int n = 1;
                if (i < 2) b[0] = '+', closesocket(accept(s[i], 0, 0));
                else n = recvfrom(s[i], b, 30, 0, 0, 0);
                while (*to) ++to;
                if (n > 0 && to < got[i] + 160) for (*to++ = ' ', *to = 0, n = 0; b[n] > ' ';) *to++ = b[n++], *to = 0;
            }
        }
    }
    for (int i = 0; i < WAITING; ++i) say("%s:%s\n", names[i], got[i][0] ? got[i] : " nothing arrives");
    ExitProcess(0);
}
