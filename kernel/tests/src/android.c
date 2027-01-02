// The start of an Android app from Windows (nt/android.cpp): a program android.exe below the folder of those packages is never run, whatever
// is in the file, and even if there is none. Whoever starts it gets an error, and the app's Id goes to the log and to the screen's owner.
// Any other program there, and one of that name elsewhere, runs as always. App Settings has a place of its own.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;

IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT int CloseHandle(HANDLE);
IMPORT int CreateDirectoryW(const u16*, void*);
IMPORT int CopyFileW(const u16*, const u16*, int);
IMPORT int DeleteFileW(const u16*);
IMPORT int RemoveDirectoryW(const u16*);

static void starts(const char* what, const u16* image, const u16* arguments) {
    u16 line[400];
    int n = 0;
    line[n++] = '"';
    for (const u16* c = image; *c; ++c) line[n++] = *c;
    line[n++] = '"', line[n++] = ' ';
    for (const u16* c = arguments; *c; ++c) line[n++] = *c;
    line[n] = 0;
    STARTUP s = {sizeof s};
    STARTED p = {0};
    if (!CreateProcessW(image, line, 0, 0, 0, 0, 0, 0, &s, &p)) {
        say("%s: error %d, process %s\n", what, GetLastError(), p.process || p.thread || p.pid ? "THERE" : "none");
        return;
    }
    u32 code = 0;
    WaitForSingleObject(p.process, 10000);
    GetExitCodeProcess(p.process, &code);
    CloseHandle(p.process), CloseHandle(p.thread);
    say("%s: runs, and ends with %d\n", what, code);
}

void start(void) {
    for (const u16* c = GetCommandLineW(); *c; ++c)
        if (c[0] == '-' && c[1] == 'S') ExitProcess(7);  // -ServerName:, or -Server: we are the program that was started
    static const u16 *root = L"C:\\Data\\Programs\\W10MAndroid", *dir = L"C:\\Data\\Programs\\W10MAndroid\\test",
                     *place = L"C:\\Data\\Programs\\W10MAndroid\\test\\android.exe", *other = L"C:\\Data\\Programs\\W10MAndroid\\test\\other.exe",
                     *above = L"C:\\Data\\Programs\\W10MAndroid\\android.exe";
    u16 self[260];
    GetModuleFileNameW(0, self, 260);
    CreateDirectoryW(root, 0), CreateDirectoryW(dir, 0);
    if (!CopyFileW(self, other, 0) || !CopyFileW(self, above, 0)) say("NO FILES: error %d\n", GetLastError());
    starts("no such file", place, L"-ServerName:A1b2.AppXcd.mca");
    CopyFileW(self, place, 0);
    starts("a placeholder", place, L"-ServerName:A1b2.AppXcd.mca");
    starts("another case", L"c:\\DATA\\programs\\w10mandroid\\TEST\\ANDROID.EXE", L"-ServerName:A2.AppXcd.mca");
    starts("no Id", place, L"-Server");
    starts("an Id of other characters", place, L"-ServerName:A 1\tx.AppXcd.mca");
    starts("an Id without an end", place, L"-ServerName:A1");
    starts("an Id that is too long", place, L"-ServerName:A1234567890123456789012345678901234567890123456789012345678901234.AppXcd.mca");
    starts("another program beside it", other, L"-ServerName:A3.AppXcd.mca");
    starts("one of its name in no package", above, L"-ServerName:A4.AppXcd.mca");
    starts("one of its name elsewhere", self, L"-ServerName:A5.AppXcd.mca");
    starts("App Settings", L"C:\\Programs\\W10M\\W10M.Settings\\settings.exe", L"-ServerName:App.AppXcd.mca");
    starts("another case of it", L"c:\\programs\\w10m\\w10m.settings\\SETTINGS.EXE", L"");
    DeleteFileW(place), DeleteFileW(other), DeleteFileW(above);
    RemoveDirectoryW(dir), RemoveDirectoryW(root);
    ExitProcess(0);
}
