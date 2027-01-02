// Security descriptors of registry keys: those of the image, of new keys, changed ones; and a key saved to a file, which
// has to have the same subkeys, values and descriptors when it is loaded again. Also what a thread sees of its own
// impersonation in its TEB, where Windows' libraries look. And the triggers that services.exe reads: from number 0 on.
// link: ntdll.dll kernelbase.dll sechost.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;
IMPORT u32 NtOpenKey(HANDLE*, u32, Attributes*);
IMPORT u32 NtCreateKey(HANDLE*, u32, Attributes*, u32, const String*, u32, u32*);
IMPORT u32 NtDeleteKey(HANDLE);
IMPORT u32 NtSaveKeyEx(HANDLE, HANDLE, u32);
IMPORT u32 NtClose(HANDLE);
IMPORT u32 NtQuerySecurityObject(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtSetSecurityObject(HANDLE, u32, void*);
IMPORT u32 RegLoadAppKeyW(const u16*, HANDLE*, u32, u32, u32);
IMPORT u32 RegOpenKeyExW(HANDLE, const u16*, u32, u32, HANDLE*);
IMPORT u32 RegSetValueExW(HANDLE, const u16*, u32, u32, const void*, u32);
IMPORT u32 RegEnumKeyExW(HANDLE, u32, u16*, u32*, u32*, u16*, u32*, void*);
IMPORT u32 RegEnumValueW(HANDLE, u32, u16*, u32*, u32*, u32*, void*, u32*);
IMPORT u32 RegCloseKey(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int DeleteFileW(const u16*);
IMPORT void* VirtualAlloc(void*, u64, u32, u32);
IMPORT int ConvertSecurityDescriptorToStringSecurityDescriptorW(void*, u32, u32, u16**, u32*);
IMPORT int ConvertStringSecurityDescriptorToSecurityDescriptorW(const u16*, u32, void**, u32*);
IMPORT int ImpersonateSelf(u32);
IMPORT int RevertToSelf(void);

#define TEST L"\\Registry\\Machine\\SOFTWARE\\Test-Keys"
static String string(const u16* s) { u16 n = 0; while (s[n]) ++n; String r = {(u16)(2 * n), (u16)(2 * n + 2), s}; return r; }

static HANDLE key(const u16* name, HANDLE root, int create) {
    String s = string(name);
    Attributes a = {sizeof a, root, &s, 0x40, 0, 0};
    HANDLE h = 0;
    u32 how, r = create ? NtCreateKey(&h, 0x2000000, &a, 0, 0, 0, &how) : NtOpenKey(&h, 0x2000000, &a);
    if (r) say("%S: error %x\n", name, r);
    return h;
}

static u8 g_sd[4096];
static u16* descriptor(HANDLE h) {
    u32 n;
    u16* text = 0;
    const u32 r = NtQuerySecurityObject(h, 7, g_sd, sizeof g_sd, &n);
    if (r || !ConvertSecurityDescriptorToStringSecurityDescriptorW(g_sd, 1, 7, &text, 0)) return L"(none)";
    return text;
}

static int same(const u16* a, const u16* b) { while (*a && *a == *b) ++a, ++b; return *a == *b; }

// A number for everything below a key: names, types and data of values, and descriptors.
static u64 g_sum;
static u32 g_keys, g_values;
static void add(const void* p, u64 n) { for (const u8* b = p; n--;) g_sum = (g_sum ^ *b++) * 1099511628211ull; }
static void everything(HANDLE h, u8* buffer) {
    ++g_keys;
    const u16* sd = descriptor(h);
    for (; *sd; ++sd) add(sd, 2);
    u16 name[512];
    for (u32 i = 0;; ++i) {
        u32 n = 512, type, size = 1 << 20;
        if (RegEnumValueW(h, i, name, &n, 0, &type, buffer, &size)) break;
        ++g_values, add(name, 2 * n), add(&type, 4), add(buffer, size);
    }
    for (u32 i = 0;; ++i) {
        u32 n = 512;
        HANDLE sub;
        if (RegEnumKeyExW(h, i, name, &n, 0, 0, 0, 0)) break;
        add(name, 2 * n);
        if (RegOpenKeyExW(h, name, 0, 0x20019, &sub)) { say("cannot open %S\n", name); continue; }
        everything(sub, buffer), RegCloseKey(sub);
    }
}

static void save(const char* what, const u16* name, const u16* file, u8* buffer) {
    HANDLE h = key(name, 0, 0), f, again;
    DeleteFileW(file);
    f = CreateFileW(file, 0xC0000000, 0, 0, 2, 0x80, 0);
    const u32 r = NtSaveKeyEx(h, f, 2);
    NtClose(f);
    g_sum = 14695981039346656037ull, g_keys = g_values = 0;
    everything(h, buffer);
    const u64 sum = g_sum;
    const u32 keys = g_keys, values = g_values;
    NtClose(h);
    const u32 l = RegLoadAppKeyW(file, &again, 0x20019, 0, 0);
    g_sum = 14695981039346656037ull, g_keys = g_values = 0;
    if (!l) everything(again, buffer), RegCloseKey(again);
    say("%s: saved %x, loaded %x, %s\n", what, r, l, keys == g_keys && values == g_values && sum == g_sum ? "the same again" : "something else");
    if (keys != g_keys || values != g_values) say("  %d keys and %d values, were %d and %d\n", g_keys, g_values, keys, values);
}

static u32 impersonating(void) {
    u8* teb;
    __asm__("mov %0, x18" : "=r"(teb));
    return *(u32*)(teb + 0x179C);
}

// services.exe reads 0, 1, 2 ... and stops at the first number that is missing. The image begins with a later one.
static void triggers(const u16* service) {
    HANDLE services = key(L"\\Registry\\Machine\\SYSTEM\\ControlSet001\\Services", 0, 0), all = 0, one;
    u16 path[64], name[64];
    u32 n = 0, there = 0, size = 64, got = 0;
    for (const u16* s = service; *s;) path[n++] = *s++;
    for (const u16* s = L"\\TriggerInfo"; (path[n++] = *s++);) {}
    RegOpenKeyExW(services, path, 0, 0x20019, &all);
    while (!RegEnumKeyExW(all, there, name, &size, 0, 0, 0, 0)) ++there, size = 64;
    for (u16 number[] = L"0"; number[0] <= '9' && !RegOpenKeyExW(all, number, 0, 0x20019, &one); ++number[0]) ++got, RegCloseKey(one);
    say("triggers of %S: %s, %s\n", service, there ? "some" : "NONE", got == there ? "numbered from 0 on" : "WITH A GAP");
    RegCloseKey(all), RegCloseKey(services);
}

void start(void) {
    say("of the image: %S\n", descriptor(key(L"\\Registry\\Machine\\SYSTEM\\ControlSet001\\Services\\ClipSVC", 0, 0)));
    HANDLE t = key(TEST, 0, 1), sub = key(L"Sub", t, 1);
    say("new key: %S\n", descriptor(t));
    say("below it the same: %s\n", same(descriptor(t), descriptor(sub)) ? "yes" : "no");
    void* sd = 0;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:SYG:SYD:P(A;CI;KA;;;SY)(A;CIIO;KR;;;WD)", 1, &sd, 0);
    say("changed, with SYSTEM as the owner: %x, %s\n", NtSetSecurityObject(t, 7, sd), same(descriptor(t), descriptor(sub)) ? "as before" : "another one");
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:SYD:P(A;CI;KA;;;SY)(A;CIIO;KR;;;WD)", 1, &sd, 0);
    say("changed: %x", NtSetSecurityObject(t, 7, sd));
    say(", %S\n", descriptor(t));
    say("new below it: %S\n", descriptor(key(L"Inherits", t, 1)));
    u8* buffer = VirtualAlloc(0, 1 << 20, 0x3000, 4);
    u16 name[] = L"Value 0";
    for (u32 i = 0; i < 8; ++i) name[6] = (u16)('0' + i), RegSetValueExW(sub, name, 0, 3, buffer, i * 9000);  // up to 63 KB
    save("the test's key", TEST, L"C:\\t\\small.dat", buffer);
    save("a large one", L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\WindowsRuntime", L"C:\\t\\large.dat", buffer);
    NtDeleteKey(key(TEST L"\\Inherits", 0, 0)), NtDeleteKey(sub), NtDeleteKey(t);
    say("impersonating: %d", impersonating());
    ImpersonateSelf(2);
    say(", %d", impersonating());
    RevertToSelf();
    say(", %d\n", impersonating());
    triggers(L"SensorService"), triggers(L"EFS"), triggers(L"bssvc");
    ExitProcess(0);
}
