// Names are found without regard to case, by what the kernel remembers of a directory (src/fs.cpp): in one with many files,
// in other scripts, and soon after a change, also if a program then sets the directory's time back, as installers do.
// link: kernelbase.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT int CreateDirectoryW(const u16*, void*);
IMPORT int RemoveDirectoryW(const u16*);
IMPORT int DeleteFileW(const u16*);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT int SetFileInformationByHandle(HANDLE, u32, const void*, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void Sleep(u32);

#define DIR L"C:\\t\\pnt-listing"
enum { MANY = 700 };

static const u16* numbered(const u16* before, u32 n, const u16* after) {
    static u16 path[80];
    u16* p = path;
    for (const u16* s = DIR L"\\"; *s;) *p++ = *s++;
    while (*before) *p++ = *before++;
    for (u32 of = 100; of; of /= 10) *p++ = (u16)('0' + n / of % 10);
    while (*after) *p++ = *after++;
    *p = 0;
    return path;
}
static int make(const u16* path) {
    HANDLE h = CreateFileW(path, 0x40000000, 7, 0, 2, 0, 0);
    return h != (HANDLE)-1 && CloseHandle(h);
}
static int there(const u16* path) { return GetFileAttributesW(path) != ~0u; }
static void time_back(void) {  // to a day in 2020
    u64 basic[5] = {0, 0, 132223104000000000ull, 0, 0};
    HANDLE h = CreateFileW(DIR, 0x100 /*FILE_WRITE_ATTRIBUTES*/, 7, 0, 3, 0x2000000 /*a directory*/, 0);
    if (!SetFileInformationByHandle(h, 0, basic, sizeof basic)) say("the time: error %d\n", GetLastError());
    CloseHandle(h);
}
static void in_another(void) {  // a process that has not looked yet
    u16 self[260], line[] = L"listing ?";
    STARTUP s = {sizeof s};
    STARTED p;
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) say("no process\n");
    else WaitForSingleObject(p.process, 10000);
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == '?') say(", in another process: %d\n", there(DIR L"\\LATER.TXT")), ExitProcess(0);

    static const u16* const others[] = {DIR L"\\Gr\u00f6\u00dfe.Txt", DIR L"\\\u6587\u4ef6.Txt", DIR L"\\\U0001F600 Smile.Txt"};
    static const u16* const asked[] = {DIR L"\\gR\u00f6\u00dfE.tXT", DIR L"\\\u6587\u4ef6.tXT", DIR L"\\\U0001F600 sMILE.tXT"};
    u32 made = 0, found = 0, wrong = 0;
    CreateDirectoryW(DIR, 0);
    DeleteFileW(DIR L"\\later.txt");  // of a run that went wrong
    for (u32 i = 0; i < MANY; ++i) made += make(numbered(L"File-", i, L".Txt"));
    Sleep(100);  // so that what it reads now holds
    for (u32 i = 0; i < MANY; ++i) found += there(numbered(L"FILE-", i, L".tXT")), wrong += there(numbered(L"FILE-", i, L".tX"));
    say("%d files, found in other letters: %d, that are not there: %d\n", made, found, wrong);
    made = found = 0;
    for (int i = 0; i < 3; ++i) made += make(others[i]);
    for (int i = 0; i < 3; ++i) found += there(asked[i]);
    say("in other scripts: %d files, found: %d, one with another accent: %d\n", made, found, there(DIR L"\\GR\u00d6\u00dfE.TXT"));

    say("a new one, before: %d", there(DIR L"\\LATER.TXT")), make(DIR L"\\later.txt"), say(", after: %d", there(DIR L"\\LATER.TXT")), in_another();
    DeleteFileW(DIR L"\\later.txt"), say("deleted: %d", there(DIR L"\\LATER.TXT")), in_another();
    time_back(), Sleep(100);
    say("the directory's time is set, before: %d", there(DIR L"\\LATER.TXT")), in_another();
    make(DIR L"\\later.txt"), time_back(), say("a new one, and the time as before: %d", there(DIR L"\\LATER.TXT")), in_another();
    Sleep(100);
    DeleteFileW(DIR L"\\LATER.txt"), time_back(), say("deleted, and the time as before: %d", there(DIR L"\\LATER.TXT")), in_another();

    for (u32 i = 0; i < MANY; ++i) DeleteFileW(numbered(L"fILE-", i, L".txt"));
    for (int i = 0; i < 3; ++i) DeleteFileW(asked[i]);
    say("all gone: %d\n", RemoveDirectoryW(DIR));
    ExitProcess(0);
}
