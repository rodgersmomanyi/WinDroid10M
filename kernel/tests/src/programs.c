// An app may not change what lies in C:\Windows and C:\Programs, by whatever way: Windows and our own service run what is there.
// Everything else about the rights of files is only written to the log (rights.cpp). The program starts itself in an app container
// for this, with handles that such an app would never get by itself. With "log" at the end nothing is refused.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u8 revision, pad; u16 control; const void *owner, *group; void *sacl, *dacl; } Descriptor;
typedef struct { u32 size; void* descriptor; i32 inherit; } Security;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT int CreateDirectoryW(const u16*, void*);
IMPORT int DeleteFileW(const u16*);
IMPORT int RemoveDirectoryW(const u16*);
IMPORT int MoveFileExW(const u16*, const u16*, u32);
IMPORT int SetFileAttributesW(const u16*, u32);
IMPORT int SetFileInformationByHandle(HANDLE, u32, const void*, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT int VirtualProtect(void*, u64, u32, u32*);
IMPORT u32 NtDeleteFile(Attributes*);
IMPORT u32 RtlAdjustPrivilege(u32, u8, u8, u8*);
IMPORT u32 NtSetSecurityObject(HANDLE, u32, const void*);
IMPORT u32 NtLoadKeyEx(Attributes*, Attributes*, u32, HANDLE, HANDLE, u32, HANDLE*, void*);
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtSaveKey(HANDLE, HANDLE);
IMPORT u32 NtCreateLowBoxToken(HANDLE*, HANDLE, u32, void*, const void*, u32, const void*, u32, void*, HANDLE*);
IMPORT int OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessAsUserW(HANDLE, const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

enum { READ = 0x80000000, WRITE = 0x40000000, APPEND = 4, SET_ATTRIBUTES = 0x100, DELETE = 0x10000, WRITE_DAC = 0x40000, WRITE_OWNER = 0x80000, MAXIMUM = 0x2000000 };
enum { NEW = 1, ALWAYS = 2, THERE = 3, EMPTIED = 5, DIRECTORY = 0x2000000, GOES = 0x4000000 };
#define DIR L"C:\\Windows\\pnt-test"
#define ONE DIR L"\\one.txt"
#define OPEN L"C:\\Programs\\pnt-test"
static const u8 packages[] = {1, 2, 0, 0, 0, 0, 0, 15, 2, 0, 0, 0, 1, 0, 0, 0}, everyone[] = {1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
static const struct { u8 head[8]; u32 sub[8]; } package = {{1, 8, 0, 0, 0, 0, 0, 15}, {2, 1, 2, 3, 4, 5, 6, 7}};

static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }
static void result(const char* what, int ok) {
    if (ok) say("  %s: yes\n", what);
    else say("  %s: error %d\n", what, GetLastError());
}
static HANDLE opened(const u16* path, u32 access, u32 how, u32 flags) { return CreateFileW(path, access, 7, 0, how, flags, 0); }
static int opens(const u16* path, u32 access, u32 how, u32 flags) {
    HANDLE h = opened(path, access, how, flags);
    return h != (HANDLE)-1 && CloseHandle(h);
}
static const char* g_text = "changed";
static int writes(HANDLE h) { u32 n; return WriteFile(h, g_text, 7, &n, 0); }
static int makes(const u16* path) {
    HANDLE h = opened(path, WRITE, NEW, 0);
    return h != (HANDLE)-1 && writes(h) && CloseHandle(h);
}
static int by_disk(void) {  // whichever of them C: is
    u16 path[] = L"\\\\?\\GLOBALROOT\\Device\\HarddiskVolume0\\Windows\\pnt-test\\one.txt";
    for (int i = 1; i < 10; ++i)
        if (path[36] = (u16)('0' + i), opens(path, READ, THERE, 0)) return opens(path, WRITE, THERE, 0);
    return 0;
}
static const Descriptor g_open = {1, 0, 0x8004};  // a list that is none: everybody may do anything

static void app(HANDLE file, HANDLE section) {
    struct { u32 replace, pad; HANDLE root; u32 length; u16 name[40]; } to = {1, 0, 0, sizeof DIR + 14, L"C:\\Windows\\pnt-test\\given.txt"};
    u64 basic[5] = {0, 0, 0, 0, 1}, size = 100;
    u32 old;
    HANDLE h, k;
    static const struct { const char* what; u32 luid; } rights[] = {{"to debug", 20}, {"to restore", 18}, {"to take what is another's", 9}, {"for a larger working set", 33}};
    u8 was;
    say("an app turns on a privilege\n");
    for (int i = 0; i < 4; ++i) say("  %s: %x\n", rights[i].what, RtlAdjustPrivilege(rights[i].luid, 1, 0, &was));
    say("an app opens a file there\n");
    result("read", opens(ONE, READ, THERE, 0)), result("write", opens(ONE, WRITE, THERE, 0)), result("append", opens(ONE, APPEND, THERE, 0));
    result("delete", opens(ONE, DELETE, THERE, 0)), result("change rights", opens(ONE, WRITE_DAC, THERE, 0)), result("take it", opens(ONE, WRITE_OWNER, THERE, 0));
    result("attributes", SetFileAttributesW(ONE, 1)), result("overwrite", opens(ONE, WRITE, ALWAYS, 0)), result("overwrite, only to read", opens(ONE, READ, ALWAYS, 0)),
        result("empty", opens(ONE, WRITE, EMPTIED, 0));
    h = opened(ONE, MAXIMUM, THERE, 0), result("whatever is allowed", h != (HANDLE)-1), result("  then write", writes(h));
    result("  its attributes", SetFileInformationByHandle(h, 0, basic, sizeof basic)), result("  delete", SetFileInformationByHandle(h, 4, "\1", 1));
    result("  its rights", !NtSetSecurityObject(h, 4, &g_open));
    say("by another name\n");
    result("capitals", opens(L"\\\\?\\c:\\WINDOWS\\PNT-TEST\\ONE.TXT", WRITE, THERE, 0)), result("a detour", opens(L"\\\\?\\GLOBALROOT\\SystemRoot\\pnt-test\\one.txt", WRITE, THERE, 0));
    result("the disk", by_disk());
    result("a short name", opens(L"C:\\Windows\\PNT-TE~1\\one.txt", WRITE, THERE, 0)), result("its data", opens(ONE L"::$DATA", WRITE, ALWAYS, 0)), result("a stream", opens(ONE L":more", WRITE, ALWAYS, 0));
    say("new ones\n");
    result("a file", makes(DIR L"\\new.txt")), result("a directory", CreateDirectoryW(DIR L"\\new", 0)), result("a DLL of Windows", makes(L"C:\\Windows\\System32\\pnt-test.dll"));
    result("among the programs", makes(L"C:\\Programs\\pnt-test.dll")), result("among the hives", opens(L"C:\\Windows\\System32\\config\\pnt-test", WRITE, NEW, 0));
    say("taken away\n");
    String s = string(L"\\??\\" ONE);
    Attributes a = {sizeof a, 0, &s, 0x40};
    result("deleted", DeleteFileW(ONE)), say("  by its name: %x\n", NtDeleteFile(&a)), result("on closing", opens(ONE, READ | DELETE, THERE, GOES));
    result("a directory", RemoveDirectoryW(DIR L"\\below")), result("a directory on closing", opens(DIR L"\\below", READ | DELETE, THERE, DIRECTORY | GOES));
    result("moved out", MoveFileExW(ONE, L"C:\\t\\pnt-out.txt", 0)), result("another name", MoveFileExW(ONE, DIR L"\\two.txt", 0));
    result("a file of its own", makes(L"C:\\t\\pnt-own.txt")), result("  moved there", MoveFileExW(L"C:\\t\\pnt-own.txt", DIR L"\\own.txt", 0));
    result("  over one there", MoveFileExW(L"C:\\t\\pnt-own.txt", ONE, 1)), result("  deleted", DeleteFileW(L"C:\\t\\pnt-own.txt"));
    result("the directory", MoveFileExW(DIR, L"C:\\Windows\\pnt-test-2", 0)), result("all of Windows", MoveFileExW(L"C:\\Windows", L"C:\\Windows.old", 0));
    say("with a handle that it was given\n");
    result("write", writes(file)), result("longer", SetFileInformationByHandle(file, 6, &size, 8)), result("attributes", SetFileInformationByHandle(file, 0, basic, sizeof basic));
    result("delete", SetFileInformationByHandle(file, 4, "\1", 1)), result("another name", SetFileInformationByHandle(file, 3, &to, sizeof to));
    say("  its rights: %x\n", NtSetSecurityObject(file, 4, &g_open));
    h = CreateFileMappingW(file, 0, 4, 0, 0, 0), result("a section of it to write into", h && MapViewOfFile(h, 2, 0, 0, 0));
    result("a section it was given", MapViewOfFile(section, 2, 0, 0, 0) != 0);
    void* view = MapViewOfFile(section, 4, 0, 0, 0);
    result("  to read", view != 0), result("  then to write", view && VirtualProtect(view, 0x1000, 4, &old));
    say("by the registry\n");
    String name = string(L"\\REGISTRY\\A\\pnt-test"), hive = string(L"\\??\\" DIR L"\\hive.dat"), one = string(L"\\??\\" ONE), user = string(L"\\REGISTRY\\MACHINE\\SOFTWARE\\Classes\\.txt");
    Attributes at = {sizeof at, 0, &name, 0x40}, from = {sizeof from, 0, &hive, 0x40};
    say("  a new hive: %x\n", NtLoadKeyEx(&at, &from, 0x10, 0, 0, 0x2000000, &k, 0));
    from.name = &one, say("  the file as a hive: %x\n", NtLoadKeyEx(&at, &from, 0x10, 0, 0, 0x2000000, &k, 0));
    at.name = &user, NtOpenKey(&k, 0x20019, &at), say("  a key into the file: %x\n", NtSaveKey(k, file));
    say("where the list lets it\n");
    result("a new file", makes(OPEN L"\\mine.txt")), result("  deleted", DeleteFileW(OPEN L"\\mine.txt"));
    ExitProcess(0);
}

static void only_logged(void) {
    result("write", opens(ONE, WRITE, THERE, 0)), result("a new file", makes(DIR L"\\new.txt")), result("deleted", DeleteFileW(DIR L"\\new.txt"));
    ExitProcess(0);
}

static u8 g_list[200];
static void add(u32 mask, const void* sid, u16 n) {
    u16 at = *(u16*)(g_list + 2);
    g_list[at] = 0, g_list[at + 1] = 3, *(u16*)(g_list + at + 2) = 8 + n, *(u32*)(g_list + at + 4) = mask;
    memcpy(g_list + at + 8, sid, n), *(u16*)(g_list + 2) = at + 8 + n, ++*(u16*)(g_list + 4);
}
static void hex(u16* at, HANDLE h) { for (int i = 0; i < 4; ++i) at[3 - i] = L"0123456789abcdef"[(u64)h >> 4 * i & 15]; }
static HANDLE number(const u16* at) { u64 h = 0; for (int i = 0; i < 4; ++i) h = h << 4 | (at[i] <= '9' ? at[i] - '0' : at[i] - 'a' + 10); return (HANDLE)h; }

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (line[-10] == '!') app(number(line - 8), number(line - 3));
    if (line[-10] == '?') only_logged();
    const int logs = *line == 'g';
    Security passed_on = {sizeof passed_on, 0, 1};
    Descriptor list = {1, 0, 0x1004, 0, 0, 0, g_list};  // protected
    Security with_list = {sizeof with_list, &list, 0};
    g_list[0] = 2, *(u16*)(g_list + 2) = 8, add(0x1F01FF, everyone, sizeof everyone), add(0x1200A9, packages, sizeof packages), add(0x1301BF, &package, 40);
    u16 self[260], args[] = L"programs ! 0000 0000";
    args[9] = logs ? '?' : '!';
    STARTUP s = {sizeof s};
    STARTED p;
    HANDLE mine, box = 0;
    g_text = "a file.";
    result("a directory in C:\\Windows", CreateDirectoryW(DIR, 0)), result("a file in it", makes(ONE)), result("a directory in it", CreateDirectoryW(DIR L"\\below", 0));
    result("one in C:\\Programs with a list", CreateDirectoryW(OPEN, &with_list));
    HANDLE file = CreateFileW(ONE, READ | WRITE | DELETE | WRITE_DAC, 7, &passed_on, THERE, 0, 0), section = CreateFileMappingW(file, &passed_on, 4, 0, 0, 0);
    hex(args + 11, file), hex(args + 16, section);
    OpenProcessToken((HANDLE)-1, MAXIMUM, &mine);
    if (NtCreateLowBoxToken(&box, mine, MAXIMUM, 0, &package, 0, 0, 0, 0, 0)) say("no app container\n");
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessAsUserW(box, self, args, 0, 0, 1, 0, 0, L"C:\\", &s, &p)) say("no process: error %d\n", GetLastError());
    else WaitForSingleObject(p.process, 20000);
    CloseHandle(section), CloseHandle(file);
    char b[20] = "";
    u32 n = 0;
    file = opened(ONE, READ, THERE, 0), ReadFile(file, b, 19, &n, 0), CloseHandle(file);
    say("the file: %s, %d bytes\n", b, n);
    result("deleted", DeleteFileW(ONE)), result("below", RemoveDirectoryW(DIR L"\\below")), result("the directory", RemoveDirectoryW(DIR)), result("the other", RemoveDirectoryW(OPEN));
    ExitProcess(0);
}
