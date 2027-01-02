// Run with kernel/tests/motion.py. Checks two independent
// readers of the same hardware, without collecting or printing any sample values.
// link: KernelBase.dll
#include "test.h"

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, const void*, u32, void*, u32, u32*, void*);
IMPORT int CloseHandle(HANDLE);

static HANDLE open_accel(u32 access) {
    const u16* path = L"\\\\?\\ROOT#PNTMOTION#0000#{c2fb0f5f-e2d2-4c78-bcd0-352a9582819d}\\0";
    return CreateFileW(path, access, 3, 0, 3, 0, 0);
}

static void check(int ok, const char* name) {
    if (!ok) {
        say("sensor: %s failed, last error %d\n", name, GetLastError());
        ExitProcess(1);
    }
}

static u32 query(HANDLE h, u32 code, u32* buffer) {
    u32 size = 0, n = 0;
    check(DeviceIoControl(h, code, 0, 0, &size, 4, &n, 0) && n == 4 && size && size <= 512, "size");
    check(DeviceIoControl(h, code, 0, 0, buffer, size, &n, 0) && n == size, "value");
    return n;
}

void start(void) {
    check(open_accel(0x40000000) == (HANDLE)-1 && GetLastError() == 5, "reject write");
    HANDLE a = open_accel(0x80000000), b = open_accel(0x80000000);
    check(a != (HANDLE)-1 && b != (HANDLE)-1, "open");
    u32 data[128], n = 0, ms = 0, interval = 800;
    check(query(a, 0x22000c, data) == 88 && data[0] == 88 && data[1] == 4 &&
          data[6] == 2 && data[11] == 10 && data[16] == 11 && data[21] == 12, "timestamp and XYZ");
    check(query(a, 0x220010, data) >= 216 && data[0] == 0x81001 && data[5] == 4, "properties");
    check(query(a, 0x220020, data) >= 152 && data[5] == 3, "thresholds");
    check(DeviceIoControl(a, 0x22001c, &interval, 4, 0, 0, &n, 0), "set interval");
    check(DeviceIoControl(a, 0x220018, 0, 0, &ms, 4, &n, 0) && n == 4 && ms == interval, "get interval");
    check(DeviceIoControl(b, 0x220018, 0, 0, &ms, 4, &n, 0) && n == 4 && ms != interval, "independent reader");
    check(DeviceIoControl(a, 0x220004, 0, 0, 0, 0, &n, 0), "start");
    check(DeviceIoControl(b, 0x220004, 0, 0, 0, 0, &n, 0), "start second");
    check(DeviceIoControl(a, 0x220008, 0, 0, 0, 0, &n, 0), "stop");
    check(CloseHandle(b) && CloseHandle(a), "close");
    say("motion sensor ok\n");
    ExitProcess(0);
}
