// Windows' pictures for a screen of another size: only those for 1440x2560 are on the drive. run.sh starts this at 1080x2400
// and at 1440x2560. At another size a missing <W>x<H>.dll or folder <W>x<H> of Windows' own is the one for 1440x2560, for who
// reads it; never for who writes, makes, renames or deletes, and never outside of C:\Windows and C:\Programs.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u32 attributes, made[2], used[2], written[2], high, low; } Data;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT int GetFileSizeEx(HANDLE, u64*);
IMPORT int GetFileAttributesExW(const u16*, u32, Data*);
IMPORT int CreateDirectoryW(const u16*, void*);
IMPORT int RemoveDirectoryW(const u16*);
IMPORT int DeleteFileW(const u16*);
IMPORT int MoveFileExW(const u16*, const u16*, u32);
IMPORT HANDLE LoadLibraryExW(const u16*, HANDLE, u32);

enum { READ = 0x80000000, WRITE = 0x40000000, DELETE = 0x10000, NEW = 1, OPEN = 3, DELETES = 0x04000000 };
#define ASSET L"C:\\Windows\\System32\\ShellChromeAssets1440x2560.dll"
#define OTHER L"C:\\Windows\\System32\\ShellChromeAssets1080x2400.dll"

static u32 g_error;
static u64 size(const u16* path, u32 access, u32 how, u32 flags) {  // 0: there is none
    u64 n = 0;
    HANDLE h = CreateFileW(path, access, 7, 0, how, flags | 0x80, 0);
    g_error = GetLastError();
    if (h == (HANDLE)-1) return 0;
    GetFileSizeEx(h, &n);
    CloseHandle(h);
    return n + 1;
}
static void tried(const char* what, const u16* path, u32 access, u32 how, u32 flags) {
    say(", %s ", what);
    if (size(path, access, how, flags)) say("done");
    else say("%d", g_error);
}
static void reads(const char* what, const u16* path, const u16* asset) {
    const u64 all = size(asset, READ, OPEN, 0), n = size(path, READ, OPEN, 0);
    Data d;
    say("%s: ", what);
    if (n) say(all && n == all ? "that for 1440x2560" : "ANOTHER FILE");
    else say("error %d", g_error);
    say(GetFileAttributesExW(path, 0, &d) ? ", attributes%s\n" : ", no attributes%s\n", "");
}
static void make(const u16* path) { size(path, WRITE, NEW, 0); }

void start(void) {
    const u64 before = size(ASSET, READ, OPEN, 0);
    say("the asset: %s\n", before > 1 ? "there" : "MISSING");
    reads("1080x2400", OTHER, ASSET);
    reads("480x800, other case", L"c:\\windows\\system32\\SHELLCHROMEASSETS480X800.DLL", ASSET);
    reads("1440x2560 itself", ASSET, ASSET);
    reads("no such asset", L"C:\\Windows\\System32\\pnt-none1080x2400.dll", ASSET);
    reads("no size", L"C:\\Windows\\System32\\ShellChromeAssets10x24.dll", ASSET);
    reads("no dll", L"C:\\Windows\\System32\\ShellChromeAssets1080x2400.exe", ASSET);
    HANDLE m = LoadLibraryExW(OTHER, 0, 0x22);  // as data
    say("loaded: %s\n", m ? "yes" : "no");

    say("not to read");
    tried("write", OTHER, WRITE, OPEN, 0);
    tried("delete", OTHER, DELETE, OPEN, 0);
    tried("deleted when closed", OTHER, READ | DELETE, OPEN, DELETES);
    say(", DeleteFile %s", DeleteFileW(OTHER) ? "DONE" : "no");
    say(", moved away %s\n", MoveFileExW(OTHER, L"C:\\t\\sizes.tmp", 0) ? "DONE" : "no");

    // Under the name of the other size there can be a file of its own. In C:\Windows\Temp, where there is nothing to spoil.
    make(L"C:\\Windows\\Temp\\pnt1440x2560.dll");
    make(L"C:\\Windows\\Temp\\pnt.tmp");
    say("a new one: %s", size(L"C:\\Windows\\Temp\\pnt1080x2400.dll", WRITE, NEW, 0) ? "made" : "NOT MADE");
    say(", deleted %s", DeleteFileW(L"C:\\Windows\\Temp\\pnt1080x2400.dll") ? "yes" : "NO");
    say(", one renamed to it %s", MoveFileExW(L"C:\\Windows\\Temp\\pnt.tmp", L"C:\\Windows\\Temp\\pnt1080x2400.dll", 0) ? "yes" : "NO");
    say(", deleted %s", DeleteFileW(L"C:\\Windows\\Temp\\pnt1080x2400.dll") ? "yes" : "NO");
    say(", that for 1440x2560 is %s\n", size(L"C:\\Windows\\Temp\\pnt1440x2560.dll", READ, OPEN, 0) ? "still there" : "GONE");
    DeleteFileW(L"C:\\Windows\\Temp\\pnt1440x2560.dll");

    CreateDirectoryW(L"C:\\Windows\\Temp\\1440x2560", 0);
    make(L"C:\\Windows\\Temp\\1440x2560\\a.txt");
    reads("in a folder of Windows'", L"C:\\Windows\\Temp\\1080x2400\\a.txt", L"C:\\Windows\\Temp\\1440x2560\\a.txt");
    DeleteFileW(L"C:\\Windows\\Temp\\1440x2560\\a.txt");
    RemoveDirectoryW(L"C:\\Windows\\Temp\\1440x2560");

    make(L"C:\\t\\photo1440x2560.dll");
    CreateDirectoryW(L"C:\\t\\1440x2560", 0);
    make(L"C:\\t\\1440x2560\\a.txt");
    reads("somebody's file", L"C:\\t\\photo1080x2400.dll", L"C:\\t\\photo1440x2560.dll");
    reads("in somebody's folder", L"C:\\t\\1080x2400\\a.txt", L"C:\\t\\1440x2560\\a.txt");
    DeleteFileW(L"C:\\t\\photo1440x2560.dll");
    DeleteFileW(L"C:\\t\\1440x2560\\a.txt");
    RemoveDirectoryW(L"C:\\t\\1440x2560");
    say("the asset in the end: %s\n", size(ASSET, READ, OPEN, 0) == before ? "as before" : "CHANGED");
    ExitProcess(0);
}
