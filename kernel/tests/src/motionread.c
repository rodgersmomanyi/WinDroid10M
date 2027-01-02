// Run with kernel/tests/motion.py. POCKETNT_INPUT feeds synthetic data in response
// to the "fixture" lines. No connection to the user's Windows session or Android sensors.
// link: KernelBase.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int ResetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetOverlappedResult(HANDLE, void*, u32*, int);
IMPORT int CancelIoEx(HANDLE, void*);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);

typedef struct { u64 status, count, offset; HANDLE event; } Overlapped;
typedef struct { HANDLE h; Overlapped io; u32 data[128]; } Reader;
#define ACCEL L"\\\\?\\ROOT#PNTMOTION#0000#{c2fb0f5f-e2d2-4c78-bcd0-352a9582819d}\\0"
#define ROTATION L"\\\\?\\ROOT#PNTMOTION#0003#{cdb5d8f7-3cfd-41c8-8542-cce622cf5d6e}\\0"

static void check(int ok, const char* what) {
    if (!ok) {
        say("sensor I/O failed at %s, last error %d\n", what, GetLastError());
        ExitProcess(1);
    }
}
static int control(Reader* r, u32 code, const void* data, u32 size, void* result, u32 cap) {
    Overlapped io = {0};
    io.event = CreateEventW(0, 1, 0, 0);
    u32 n = 0;
    int ok = DeviceIoControl(r->h, code, data, size, result, cap, &n, &io);
    if (!ok && GetLastError() == 997)
        ok = WaitForSingleObject(io.event, 2000) == 0 && GetOverlappedResult(r->h, &io, &n, 0);
    CloseHandle(io.event);
    return ok;
}
static void begin(Reader* r, const u16* name) {
    r->h = CreateFileW(name, 0x80000000, 3, 0, 3, 0x40000000, 0);
    check(r->h != (HANDLE)-1, "open");
    r->io.event = CreateEventW(0, 1, 0, 0);
    check(!!r->io.event, "event");
    check(control(r, 0x220004, 0, 0, 0, 0), "start");
}
static void end(Reader* r) {
    check(CloseHandle(r->h) && CloseHandle(r->io.event), "close");
}
static void pending(Reader* r) {
    u32 n = 0;
    ResetEvent(r->io.event);
    check(!ReadFile(r->h, r->data, sizeof r->data, &n, &r->io) && GetLastError() == 997, "pending read");
}
static void receive(Reader* r, u32 fields) {
    check(WaitForSingleObject(r->io.event, 2000) == 0, "sample timeout");
    u32 n = 0;
    check(GetOverlappedResult(r->h, &r->io, &n, 0), "sample");
    check(n >= 32 + fields*40 && r->data[0] == 0x81001 && r->data[5] == fields &&
          r->data[7] == fields && r->data[12] == 2 && r->data[13] == 64, "timestamp and fields");
}
static void cancelled(Reader* r) {
    u32 n = 0;
    check(WaitForSingleObject(r->io.event, 2000) == 0, "cancellation timeout");
    check(!GetOverlappedResult(r->h, &r->io, &n, 0), "expected cancellation, got data");
    check(GetLastError() == 995, "cancellation status");
}
static void still_waiting(Reader* r, const char* label) {
    check(WaitForSingleObject(r->io.event, 180) == 258, label);
}

void start(void) {
    Reader a = {0}, b = {0}, q = {0};
    begin(&a, ACCEL);
    begin(&b, ACCEL);
    u32 thresholds[128] = {0};
    check(control(&a, 0x220020, 0, 0, thresholds, sizeof thresholds) && thresholds[5] == 3, "get thresholds");
    thresholds[33] = 0x7fc00000;
    check(!control(&a, 0x220024, thresholds, 152, 0, 0), "reject NaN threshold");
    thresholds[33] = thresholds[35] = thresholds[37] = 0;
    check(control(&b, 0x220024, thresholds, 152, 0, 0), "streaming thresholds");
    pending(&a);
    pending(&b);
    say("fixture stale\n");
    still_waiting(&a, "stale sample");
    say("fixture faceup\n");
    receive(&a, 4);
    receive(&b, 4);
    // PKEY_SensorData_AccelerationZ in g, with the opposite sign to Android.
    union { u32 bits; float x; } z = {a.data[48]};
    check(a.data[36] == 12 && a.data[37] == 4 && z.x < -.999f && z.x > -1.001f, "gravity units");
    pending(&a);
    pending(&b);
    Sleep(64);
    say("fixture faceup\n");
    receive(&b, 4);
    still_waiting(&a, "threshold isolation");
    pending(&b);
    say("fixture resume\n");
    receive(&a, 4);
    receive(&b, 4);
    pending(&a);
    check(CancelIoEx(a.h, &a.io), "CancelIoEx");
    cancelled(&a);
    pending(&a);
    check(control(&a, 0x220008, 0, 0, 0, 0), "stop");
    cancelled(&a);
    end(&a);

    begin(&q, ROTATION);
    pending(&q);
    say("fixture identity\n");
    receive(&q, 7);
    check(q.data[20] == 70 && q.data[44] == 73 && q.data[52] == 23 && q.data[60] == 74 &&
          q.data[78] == 0, "quaternion, accuracy and magnetic fallback");
    pending(&q);
    Sleep(64);
    say("fixture reverse\n");
    still_waiting(&q, "opposite quaternion sign");
    say("fixture turn\n");
    receive(&q, 7);
    pending(&q);
    pending(&b);
    still_waiting(&b, "no duplicate reads");
    say("fixture off\n");
    cancelled(&q);
    cancelled(&b);
    // The fixture tries a stale reconnect after revocation.
    Sleep(80);
    check(!control(&q, 0x220004, 0, 0, 0, 0), "restart after revocation");
    check(CreateFileW(ACCEL, 0x80000000, 3, 0, 3, 0, 0) == (HANDLE)-1, "open after revocation");
    end(&b);
    end(&q);
    say("motion I/O ok\n");
    ExitProcess(0);
}
