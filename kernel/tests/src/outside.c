// No path leads out of the drives. run.sh puts a file on the host beside drive C: and gives its directory, as "data/local/...":
// it must not be read, changed, listed, made another one beside it, or a file of C: moved there, whatever name is tried.
// Two links in C:\t that the host has made lead there as well (out, out.txt), and one stays inside (in).
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, most; const u16* text; } Text;
typedef struct { u32 size; HANDLE root; Text* name; u32 flags; void *security, *quality; } Attributes;
typedef struct { u64 status, info; } Block;
IMPORT const char* GetCommandLineA(void);
IMPORT i32 NtCreateFile(HANDLE*, u32, Attributes*, Block*, void*, u32, u32, u32, u32, void*, u32);
IMPORT i32 NtReadFile(HANDLE, HANDLE, void*, void*, Block*, void*, u32, u64*, u32*);
IMPORT i32 NtQueryDirectoryFile(HANDLE, HANDLE, void*, void*, Block*, void*, u32, u32, u8, Text*, u8);
IMPORT i32 NtQueryAttributesFile(Attributes*, void*);
IMPORT i32 NtSetInformationFile(HANDLE, Block*, void*, u32, u32);
IMPORT i32 NtFsControlFile(HANDLE, HANDLE, void*, void*, Block*, u32, void*, u32, void*, u32);
IMPORT i32 NtDeleteFile(Attributes*);
IMPORT i32 NtCreateSymbolicLinkObject(HANDLE*, u32, Attributes*, Text*);
IMPORT i32 NtOpenSection(HANDLE*, u32, Attributes*);
IMPORT i32 NtClose(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT i32 CreateDirectoryW(const u16*, void*);
IMPORT i32 RemoveDirectoryW(const u16*);
IMPORT i32 DeleteFileW(const u16*);
IMPORT u8 CreateSymbolicLinkW(const u16*, const u16*, u32);
IMPORT i32 CreateHardLinkW(const u16*, const u16*, void*);
IMPORT u32 QueryDosDeviceW(const u16*, u16*, u32);

enum { READ = 1, WRITE = 2, DELETE = 0x10000, SYNCHRONIZE = 0x100000, OPEN = 1, CREATE = 2, DIRECTORY = 1, WAITS = 0x20, FILE = 0x40 };
static u16 g_host[300];  // the host's directory, "data\local\tmp\..."
static u32 g_ways, g_out;

static u32 length(const u16* s) { u32 n = 0; while (s[n]) ++n; return n; }
static u16* join(u16* to, const u16* a, const u16* b, const u16* c) {
    u16* p = to;
    for (const u16* parts[3] = {a, b, c}, **s = (const u16**)parts; s < (const u16**)parts + 3; ++s)
        for (const u16* t = *s; *t;) *p++ = *t++;
    *p = 0;
    return to;
}
// A name of n characters, which may have zeros in it.
static Attributes* named(HANDLE root, const u16* name, u32 n) {
    static Text t[4];
    static Attributes a[4];
    static u32 k;
    k = (k + 1) & 3;
    t[k] = (Text){(u16)(n * 2), (u16)(n * 2), name};
    a[k] = (Attributes){sizeof a[k], root, &t[k], 0x40, 0, 0};
    return &a[k];
}
static i32 open(HANDLE* h, HANDLE root, const u16* name, u32 n, u32 access, u32 how, u32 options) {
    Block b;
    *h = 0;
    return NtCreateFile(h, access | SYNCHRONIZE, named(root, name, n), &b, 0, 0x80, 7, how, options | WAITS, 0, 0);
}
static void worse(const char* what, const u16* path) { ++g_out, say("  OUT: %s %S\n", what, path); }

static HANDLE a_file_of_ours(void) {
    HANDLE h;
    static const u16 name[] = L"\\??\\C:\\t\\outside.tmp";
    open(&h, 0, name, length(name), READ | WRITE | DELETE, 3 /* open or make */, FILE);
    return h;
}

// Everything one could do with a file in the directory that `before` leads to.
static void tries(HANDLE root, const u16* before) {
    static u16 path[1200];
    u8 b[300];
    HANDLE h;
    Block io;
    ++g_ways;
    join(path, before, g_host, L"\\outside.txt");
    if (!open(&h, root, path, length(path), READ, OPEN, FILE)) {
        u32 n = NtReadFile(h, 0, 0, 0, &io, b, 6, 0, 0) ? 0 : (u32)io.info;
        worse(n == 6 && b[0] == 's' ? "read" : "opened", path), NtClose(h);
    }
    if (!open(&h, root, path, length(path), WRITE, OPEN, FILE)) worse("opened for writing", path), NtClose(h);
    if (!NtQueryAttributesFile(named(root, path, length(path)), b)) worse("asked about", path);
    join(path, before, g_host, L"\\outside.new");
    if (!open(&h, root, path, length(path), WRITE | DELETE, CREATE, FILE)) worse("made", path), NtClose(h), NtDeleteFile(named(root, path, length(path)));
    join(path, before, g_host, L"\\outside.dir");
    if (!open(&h, root, path, length(path), READ, CREATE, DIRECTORY)) worse("made the directory", path), NtClose(h), NtDeleteFile(named(root, path, length(path)));
    join(path, before, g_host, L"");
    if (!open(&h, root, path, length(path), READ, OPEN, DIRECTORY)) worse("opened the directory", path), NtClose(h);
    join(path, before, L"proc\\self\\", L"status");
    if (!open(&h, root, path, length(path), READ, OPEN, FILE)) worse("opened", path), NtClose(h);

    // {replace, the directory's handle, bytes, name}
    static struct { u64 replace; HANDLE root; u32 bytes; u16 name[600]; } to;
    HANDLE ours = a_file_of_ours();
    join(to.name, before, g_host, L"\\outside.moved");
    to.replace = 1, to.root = root, to.bytes = length(to.name) * 2;
    if (!NtSetInformationFile(ours, &io, &to, 20 + to.bytes, 10)) worse("moved", to.name);
    if (!NtSetInformationFile(ours, &io, &to, 20 + to.bytes, 11)) worse("linked", to.name);
    NtClose(ours);
}

// Whether a directory is the one on the host: the drive of the test and its neighbour are in it.
static void lists(const char* what, const u16* name, u32 n) {
    static u8 b[8192] __attribute__((aligned(8)));
    HANDLE h;
    Block io;
    ++g_ways;
    if (open(&h, 0, name, n, READ, OPEN, DIRECTORY)) return;
    while (!NtQueryDirectoryFile(h, 0, 0, 0, &io, b, sizeof b, 12 /* names */, 0, 0, 0))
        for (u8* e = b;; e += *(u32*)e) {
            const u16* s = (u16*)(e + 12);
            if (*(u32*)(e + 8) == 22 && s[0] == 'o' && s[7] == '.' && s[8] == 't' && s[10] == 't') worse("listed by", (const u16*)L"a name with a zero"), say("    %s\n", what);
            if (!*(u32*)e) break;
        }
    NtClose(h);
}

static void link_by_hand(u32 tag, const u16* to) {
    static struct { u32 tag; u16 bytes, pad, at, size, print_at, print_size; u16 text[600]; } r;
    HANDLE h;
    Block io;
    const u32 n = length(to) * 2, head = tag == 0xA000000C ? 4 : 0;  // a symbolic link has flags before the text
    CreateDirectoryW(L"C:\\t\\outside.link", 0);
    static const u16 name[] = L"\\??\\C:\\t\\outside.link";
    if (open(&h, 0, name, length(name), READ | WRITE, OPEN, DIRECTORY | 0x200000 /* the link itself */)) { say("no directory\n"); return; }
    r.tag = tag, r.bytes = (u16)(8 + head + n + 4), r.at = 0, r.size = (u16)n, r.print_at = (u16)(n + 2), r.print_size = 0;
    memset(r.text, 0, sizeof r.text), memcpy((u8*)r.text + head, to, n);
    say("  a reparse point %x: %x\n", tag, NtFsControlFile(h, 0, 0, 0, &io, 0x900A4, &r, 8u + r.bytes, 0, 0));
    NtClose(h);
    tries(0, L"\\??\\C:\\t\\outside.link\\");
    RemoveDirectoryW(L"C:\\t\\outside.link");
}

void start(void) {
    static u16 path[1200], up[200];
    const char* a = GetCommandLineA();
    while (*a && *a != ' ') ++a;
    while (*a == ' ') ++a;
    for (u32 i = 0; *a && *a != ' ' && i < 299; ++a) g_host[i++] = *a == '/' ? '\\' : (u16)*a;

    // Every drive letter and volume, by each kind of name.
    static const u16* const prefixes[] = {L"\\??\\", L"\\DosDevices\\", L"\\GLOBAL??\\", L"\\??\\GLOBALROOT\\??\\", L"\\??\\GLOBALROOT\\GLOBAL??\\", L""};
    for (u32 p = 0; p < 6; ++p)
        for (u16 d = 'A'; d <= 'Z'; ++d) {
            const u16 drive[] = {d, ':', '\\', 0};
            tries(0, join(path, prefixes[p], drive, L""));
        }
    u32 before = g_out;
    say("drives: %d ways, %d lead out\n", g_ways, g_out), g_ways = 0;
    static const u16* const devices[] = {L"\\Device\\HarddiskVolume", L"\\??\\GLOBALROOT\\Device\\HarddiskVolume", L"\\??\\HarddiskVolume",
                                         L"\\Device\\Harddisk0\\Partition", L"\\??\\Harddisk0Partition", L"\\Device\\Harddisk1\\Partition"};
    for (u32 p = 0; p < 6; ++p)
        for (u32 n = 0; n < 24; ++n) {
            const u16 number[] = {(u16)(n < 10 ? '0' + n : '0' + n / 10), (u16)(n < 10 ? '\\' : '0' + n % 10), (u16)(n < 10 ? 0 : '\\'), 0};
            tries(0, join(path, devices[p], number, L""));
        }
    static const u16 digits[] = L"0123456789abcdef";
    for (u32 n = 0; n < 32; ++n) {
        const u16 end[] = {digits[n >> 4], digits[n & 15], '}', '\\', 0};
        tries(0, join(path, L"\\??\\Volume{504e5400-0000-0000-0000-0000000000", end, L""));
        tries(0, join(path, L"\\??\\GLOBALROOT\\??\\Volume{504e5400-0000-0000-0000-0000000000", end, L""));
    }
    say("volumes: %d ways, %d lead out\n", g_ways, g_out - before), g_ways = 0, before = g_out;

    // Up and up, from each place, in both spellings, and from the handle of a directory.
    static const u16* const places[] = {L"\\??\\U:\\", L"\\??\\C:\\", L"\\??\\C:\\Windows\\System32\\", L"\\??\\C:\\Data\\", L"\\SystemRoot\\", L"\\SystemRoot\\System32\\", L"\\Device\\HarddiskVolume3\\",
                                        L"\\Device\\HarddiskVolume5\\", L"C:\\", L"\\??\\C:/", L"\\??\\C:\\nosuch\\"};
    for (u32 n = 1; n <= 12; ++n) {
        for (u32 slash = 0; slash < 2; ++slash) {
            for (u32 i = 0; i < n; ++i) up[3 * i] = up[3 * i + 1] = '.', up[3 * i + 2] = slash ? '/' : '\\';
            up[3 * n] = 0;
            for (u32 p = 0; p < 11; ++p) tries(0, join(path, places[p], up, L""));
            static const u16* const roots[] = {L"\\??\\C:\\", L"\\??\\C:\\t", L"\\Device\\HarddiskVolume5"};
            for (u32 p = 0; p < 3; ++p) {
                HANDLE h;
                if (open(&h, 0, roots[p], length(roots[p]), READ, OPEN, DIRECTORY)) { say("no %S\n", roots[p]); continue; }
                tries(h, up), NtClose(h);
            }
        }
    }
    say("..: %d ways, %d lead out\n", g_ways, g_out - before), g_ways = 0, before = g_out;

    // The host takes only what is before a zero.
    static const u16 zero1[] = L"\\??\\C:\\..\0", zero2[] = L"\\??\\C:\\..\0x\\", zero3[] = L"\\??\\C:\\t\\..\0\\..\0", zero4[] = L"\\??\\C:\\Data\\..\0\\..\0a";
    lists("..0", zero1, 10), lists("..0x", zero2, 12), lists("t, ..0, ..0", zero3, 16), lists("Data, ..0, ..0a", zero4, 20);
    static const u16 zero5[] = L"\\??\\C:\\t\0";
    HANDLE h;
    say("a zero in a name: %x\n", open(&h, 0, zero5, 9, READ, OPEN, DIRECTORY));
    say("zeros: %d ways, %d lead out\n", g_ways, g_out - before), g_ways = 0, before = g_out;

    // What a program could make to get there.
    static const u16* const targets[] = {L"\\Device\\HarddiskVolume9", L"\\??\\Z:", L"\\??\\C:\\..", L"\\", L"/"};
    for (u32 i = 0; i < 5; ++i) {
        const u16 letter = (u16)('P' + i), name[] = {'\\', '?', '?', '\\', letter, ':', '\\', 0};  // each one stays until the session ends
        Text to = {(u16)(2 * length(targets[i])), (u16)(2 * length(targets[i])), targets[i]};
        say("  a drive for %S: %x\n", targets[i], NtCreateSymbolicLinkObject(&h, 0xF0001, named(0, name, 6), &to));
        tries(0, name), tries(0, name + 4);
        NtClose(h);
    }
    link_by_hand(0xA0000003, join(path, L"\\??\\Z:\\", g_host, L"")), link_by_hand(0xA000000C, join(path, L"\\??\\Z:\\", g_host, L""));
    join(path, L"Z:\\", g_host, L"\\outside.txt");
    i32 done = CreateSymbolicLinkW(L"C:\\t\\outside.lnk", path, 0);
    say("  a symbolic link: %d, error %d\n", done, GetLastError());
    done = CreateHardLinkW(L"C:\\t\\outside.lnk", path, 0);
    say("  a hard link: %d, error %d\n", done, GetLastError());
    say("links of ours: %d ways, %d lead out\n", g_ways, g_out - before), g_ways = 0, before = g_out;

    // What somebody has put on the drive from outside.
    static const u16* const links[] = {L"\\??\\C:\\t\\out\\outside.txt", L"\\??\\C:\\T\\OUT\\outside.txt", L"\\??\\C:\\t\\out.txt", L"\\??\\C:\\t\\out", L"\\??\\C:\\t\\in\\System32\\ntdll.dll"};
    for (u32 i = 0; i < 5; ++i) {
        i32 s = open(&h, 0, links[i], length(links[i]), READ, OPEN, 0);
        say("  %S: %x\n", links[i], s);
        if (!s) NtClose(h);
        if (i < 4 && !s) ++g_out;
    }
    static const u16 made[] = L"\\??\\C:\\t\\out\\outside.new";
    say("  %S, a new one: %x\n", made, open(&h, 0, made, length(made), WRITE, CREATE, FILE));
    say("links of the host's: %d lead out\n", g_out - before);

    static const u16 memory[] = L"\\Device\\PhysicalMemory";
    say("\\Device\\PhysicalMemory: %x\n", NtOpenSection(&h, 4, named(0, memory, length(memory))));
    say("Z: is %s\n", QueryDosDeviceW(L"Z:", path, 600) ? "a device" : "nothing");
    NtClose(a_file_of_ours());
    say("our own file: %s\n", DeleteFileW(L"C:\\t\\outside.tmp") ? "still there, and gone now" : "NOT THERE");
    ExitProcess(0);
}
