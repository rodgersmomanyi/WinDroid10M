// The disk, its volumes and mount points: that all ways to ask give the same answer. Prints no sizes that depend on the host.
// And that a file can be replaced by a handle that may not write.
// link: kernelbase.dll cfgmgr32.dll ntdll.dll
#include "test.h"
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT int DeviceIoControl(HANDLE, u32, void*, u32, void*, u32, u32*, void*);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT int GetVolumeNameForVolumeMountPointW(const u16*, u16*, u32);
IMPORT int GetVolumePathNameW(const u16*, u16*, u32);
IMPORT int GetVolumePathNamesForVolumeNameW(const u16*, u16*, u32, u32*);
IMPORT int GetVolumeInformationW(const u16*, u16*, u32, u32*, u32*, u32*, u16*, u32);
IMPORT u32 GetFinalPathNameByHandleW(HANDLE, u16*, u32, u32);
IMPORT u32 QueryDosDeviceW(const u16*, u16*, u32);
IMPORT u32 GetDriveTypeW(const u16*);
IMPORT u32 GetLogicalDrives(void);
IMPORT int GetFileInformationByHandle(HANDLE, u32*);
IMPORT int DeleteFileW(const u16*);
IMPORT int SetFileAttributesW(const u16*, u32);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT int UnmapViewOfFile(const void*);
IMPORT i32 NtCreateFile(HANDLE*, u32, void*, void*, void*, u32, u32, u32, u32, void*, u32);
IMPORT i32 NtWriteFile(HANDLE, HANDLE, void*, void*, void*, const void*, u32, u64*, u32*);
IMPORT int CM_Get_Device_Interface_List_SizeW(u32*, const GUID*, const u16*, u32);
IMPORT int CM_Get_Device_Interface_ListW(const GUID*, const u16*, u16*, u32, u32);

static u8 buf[4096];
static u16 text[600], other[600];

static HANDLE open(const u16* name, u32 access, u32 flags) {
    HANDLE h = CreateFileW(name, access, 7, 0, 3, flags, 0);
    if (h == (HANDLE)-1) say("%S: error %d\n", name, GetLastError());
    return h;
}

static void paths(const u16* path) {
    say("%S\n", path);
    HANDLE h = open(path, 0x80000000, 0x02000000);
    if (h != (HANDLE)-1) {
        for (u32 f = 0; f < 3; ++f) {  // VOLUME_NAME_DOS, _GUID, _NT
            u32 n = GetFinalPathNameByHandleW(h, text, 600, f);
            say("  %S\n", n ? text : L"none");
        }
        CloseHandle(h);
    }
    text[0] = 0;
    GetVolumePathNameW(path, text, 600);
    u32 serial = 0;
    other[0] = 0;
    GetVolumeInformationW(text, other, 600, &serial, 0, 0, 0, 0);
    say("  on %S: %S %x, attributes %x\n", text, other, serial, GetFileAttributesW(path));
}

static void about(HANDLE h) {
    u32 n = 0;
    u32 number[3] = {0};
    int ok = DeviceIoControl(h, 0x2D1080, 0, 0, number, 12, &n, 0);
    say("  number: %d, type %d disk %d partition %d\n", ok, number[0], number[1], number[2]);
    ok = DeviceIoControl(h, 0x70048, 0, 0, buf, sizeof buf, &n, 0);
    say("  partition: %d, style %d number %d '%S'\n", ok, *(u32*)buf, *(u32*)(buf + 24), buf + 72);
    u64 start = *(u64*)(buf + 8), length = *(u64*)(buf + 16), all = 0;
    ok = DeviceIoControl(h, 0x7405C, 0, 0, &all, 8, &n, 0);
    say("  length: %d, %s\n", ok, all == length ? "the same" : "another");
    u64 extent[4] = {0};
    if (DeviceIoControl(h, 0x560000, 0, 0, extent, 32, &n, 0))
        say("  extents: %d on disk %d, %s\n", (u32)extent[0], (u32)extent[1], extent[2] == start && extent[3] == length ? "the same" : "another");
}

static void list(const char* name, u8 first) {
    GUID g = {0x53f56300u | first, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};
    u32 size = 0;
    int r = CM_Get_Device_Interface_List_SizeW(&size, &g, 0, 0);
    say("%s: %d", name, r);
    u16* names = (u16*)buf;
    r = size * 2 <= sizeof buf ? CM_Get_Device_Interface_ListW(&g, 0, names, size, 0) : -1;
    say(" %d\n", r);
    for (; *names; ) {
        say("  %S\n", names);
        HANDLE h = open(names, 0, 0);
        u32 number[3] = {0}, n;
        DeviceIoControl(h, 0x2D1080, 0, 0, number, 12, &n, 0);
        say("    partition %d\n", number[2]);
        CloseHandle(h);
        while (*names++) {}
    }
}

// A file of five bytes is replaced by a handle that may only ask for its attributes, or read: that takes the right to write to the
// file, which the handle does not get by it.
static u32 size_of(const u16* path) {
    u32 info[13] = {0};
    HANDLE h = open(path, 0, 0);
    GetFileInformationByHandle(h, info), CloseHandle(h);
    return info[9];
}
static void five_bytes(const u16* path) {
    u32 n;
    HANDLE h = CreateFileW(path, 0x40000000, 7, 0, 2, 0, 0);
    WriteFile(h, "hello", 5, &n, 0), CloseHandle(h);
}
static i32 replace(HANDLE* h, u32 access, u32 how, u64* done) {
    static u16 path[] = L"\\??\\C:\\Data\\Users\\Public\\disk.tmp";
    struct { u16 bytes, room; u16* s; } name = {sizeof path - 2, sizeof path, path};
    struct { u64 size; void *root, *name; u64 attributes; void *security, *quality; } a = {sizeof a, 0, &name, 0x40, 0, 0};
    u64 block[2] = {0};
    i32 s = NtCreateFile(h, access | 0x100000, &a, block, 0, 0x80, 7, how, 0x60, 0, 0);
    *done = block[1];
    return s;
}
static void replaced(const u16* path) {
    static const struct { const char* what; u32 access, how; } ways[] = {{"superseded", 0x80, 0}, {"overwritten", 0x80, 4}, {"overwritten or made", 0x80, 5}, {"the same, to read", 0x80000000, 5}};
    u64 done, at = 0;
    HANDLE h;
    for (u32 i = 0; i < 4; ++i) {
        five_bytes(path);
        i32 s = replace(&h, ways[i].access, ways[i].how, &done);
        say("%s: %x, %d, %d bytes\n", ways[i].what, s, (u32)done, size_of(path));
        if (s) continue;
        u64 block[2];
        s = NtWriteFile(h, 0, 0, 0, block, "again", 5, &at, 0);
        say("  written by the handle: %x, %d bytes\n", s, size_of(path));
        five_bytes(path);
        HANDLE section = CreateFileMappingW(h, 0, 4 /*PAGE_READWRITE*/, 0, 0, 0);
        void* view = section ? MapViewOfFile(section, 2 /*FILE_MAP_WRITE*/, 0, 0, 0) : 0;
        say("  a view to write to: %s\n", view ? "GIVEN" : "refused");
        if (view) UnmapViewOfFile(view);
        if (section) CloseHandle(section);
        CloseHandle(h);
    }
    five_bytes(path), SetFileAttributesW(path, 1);
    say("a read-only one: %x", replace(&h, 0x80, 5, &done)), say(", %d bytes\n", size_of(path));
    SetFileAttributesW(path, 0x80);
    HANDLE other = CreateFileW(path, 0x80000000, 1, 0, 3, 0, 0);  // nobody else may write
    say("one in use: %x", replace(&h, 0x80, 5, &done)), say(", %d bytes\n", size_of(path));
    CloseHandle(other), DeleteFileW(path);
    say("none there: %x", replace(&h, 0x80, 4, &done)), say(" %x", replace(&h, 0x80, 5, &done)), say(", %d\n", (u32)done);
    CloseHandle(h), DeleteFileW(path);
}

void start(void) {
    u32 n = 0;
    list("disks", 0x07);
    list("volumes", 0x0d);
    HANDLE h = open(L"\\\\.\\PhysicalDrive0", 0, 0);
    int ok = DeviceIoControl(h, 0x70050, 0, 0, buf, 100, &n, 0);
    say("layout, no room: %d %d\n", ok, GetLastError());
    ok = DeviceIoControl(h, 0x70050, 0, 0, buf, sizeof buf, &n, 0);
    say("layout: %d, %d bytes, style %d, id %x\n", ok, n, *(u32*)buf, *(u32*)(buf + 8));
    u64 end = 0;
    for (u32 i = 0; i < *(u32*)(buf + 4); ++i) {
        u8* p = buf + 48 + 144 * i;
        say("  %d %S %s\n", *(u32*)(p + 24), p + 72, *(u64*)(p + 8) >= end ? "in order" : "overlaps");
        end = *(u64*)(p + 8) + *(u64*)(p + 16);
    }
    u32 query[3] = {0};
    ok = DeviceIoControl(h, 0x2D1400, query, 12, buf, sizeof buf, &n, 0);
    say("device: %d, %d bytes, bus %d, %s %s\n", ok, n, *(u32*)(buf + 28), buf + *(u32*)(buf + 12), buf + *(u32*)(buf + 16));
    about(h);
    CloseHandle(h);
    const u16* const volumes[] = {L"\\\\.\\C:", L"\\\\?\\Harddisk0Partition5", L"\\\\?\\GLOBALROOT\\Device\\HarddiskVolume2"};
    for (int i = 0; i < 3; ++i) {
        say("%S\n", volumes[i]);
        if ((h = open(volumes[i], 0, 0)) == (HANDLE)-1) continue;
        about(h);
        CloseHandle(h);
    }
    // C:\Data as a mount point
    say("C:\\Data: attributes %x, drive type %d\n", GetFileAttributesW(L"C:\\Data"), GetDriveTypeW(L"C:\\Data\\"));
    h = open(L"C:\\Data", 0, 0x02200000);
    ok = DeviceIoControl(h, 0x900A8, 0, 0, buf, sizeof buf, &n, 0);
    say("  link: %d, tag %x to %S\n", ok, *(u32*)buf, buf + 16);
    CloseHandle(h);
    h = open(L"C:\\Data", 0, 0x02000000);
    ok = DeviceIoControl(h, 0x900A8, 0, 0, buf, sizeof buf, &n, 0);
    say("  the root behind it: %d %d\n", ok, GetLastError());
    CloseHandle(h);
    ok = GetVolumeNameForVolumeMountPointW(L"C:\\Data\\", text, 600);
    say("  volume: %d %S\n", ok, text);
    ok = GetVolumePathNamesForVolumeNameW(text, other, 600, &n);
    say("  seen at: %d %S\n", ok, other);
    n = QueryDosDeviceW(L"C:", text, 600);
    say("C: is %S, drives %x\n", n ? text : L"nothing", GetLogicalDrives());
    paths(L"C:\\Windows\\System32\\ntdll.dll");
    paths(L"C:\\Data\\Users\\Public");
    paths(L"C:\\Data");
    paths(L"\\\\?\\Volume{504e5400-0000-0000-0000-000000000005}\\Users");
    // U:, the other name of the partition Data on a phone: the same files, and no drive more
    n = QueryDosDeviceW(L"U:", text, 600);
    say("U: is %S, drive type %d\n", n ? text : L"nothing", GetDriveTypeW(L"U:\\"));
    ok = GetVolumeNameForVolumeMountPointW(L"U:\\", text, 600);
    say("  volume: %d %S\n", ok, text);
    paths(L"U:\\Users\\Public");
    paths(L"U:\\..\\..\\Users");
    static const u16 by_c[] = L"C:\\Data\\Users\\Public\\disk.tmp", by_u[] = L"U:\\Users\\Public\\disk.tmp";
    h = CreateFileW(by_u, 0xC0000000, 0, 0, 2, 0, 0);  // nobody else may open it
    say("  a new file by U:: %s\n", h != (HANDLE)-1 ? "made" : "NOT MADE");
    HANDLE second = CreateFileW(by_c, 0x80000000, 7, 0, 3, 0, 0);
    say("  by C: meanwhile: %s, error %d\n", second != (HANDLE)-1 ? "OPENED" : "not opened", GetLastError());
    CloseHandle(h);
    u32 one[13] = {0}, two[13] = {1};
    GetFileInformationByHandle(h = open(by_c, 0, 0), one), CloseHandle(h);
    GetFileInformationByHandle(h = open(by_u, 0, 0), two), CloseHandle(h);
    say("  the file by both names: %s\n", one[7] == two[7] && one[11] == two[11] && one[12] == two[12] ? "the same" : "ANOTHER");
    ok = DeleteFileW(by_c);
    say("  deleted by C:: %d, by U: attributes %x\n", ok, GetFileAttributesW(by_u));
    replaced(by_c);
    ExitProcess(0);
}
