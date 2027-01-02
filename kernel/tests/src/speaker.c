// The sound device as programs see it (MMDeviceEnumerator): a default output, and a default microphone.
// link: kernelbase.dll combase.dll
#include "test.h"

IMPORT void Sleep(u32);
IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);
IMPORT void CoTaskMemFree(void*);

static const GUID kEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID kIEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};

typedef struct { GUID set; u32 id; } Key;
typedef struct { u16 type, a, b, c; union { u16* text; u32 number; struct { u32 size; u8* data; } blob; }; } Value;
#define CALL(o, slot, ...) (((i32 (*)(void*, ...))(*(void***)(o))[slot])((o), ##__VA_ARGS__))

static const Key kName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
static const Key kFormat = {{0xf19f064d, 0x082c, 0x4e27, {0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c}}, 0};
static const char* const kFlow[] = {"playing", "recording"};

static void show(void* device) {
    u16* id = 0;
    u32 state = 0;
    void* store = 0;
    CALL(device, 5, &id);
    CALL(device, 6, &state);
    say("  %S, state %d\n", id, state);
    CoTaskMemFree(id);
    if (CALL(device, 4, 0, &store)) return;
    Value v;
    memset(&v, 0, sizeof v);
    if (!CALL(store, 5, &kName, &v) && v.type == 31) say("  name \"%S\"\n", v.text);
    memset(&v, 0, sizeof v);
    if (!CALL(store, 5, &kFormat, &v) && v.type == 65 && v.blob.size >= 16) {
        const u16* f = (const u16*)v.blob.data;
        say("  %d channels, %d Hz, %d bits\n", f[1], *(const u32*)(f + 2), f[7]);
    }
    CALL(store, 2);
}

void start(void) {
    CoInitializeEx(0, 0);
    void* devices = 0;
    i32 e = CoCreateInstance(&kEnumerator, 0, 0x17, &kIEnumerator, &devices);
    if (e) { say("no enumerator: %x\n", e); ExitProcess(1); }
    // The endpoint is made when the service starts, which may just have happened.
    void* device = 0;
    for (int i = 0; i < 100 && (e = CALL(devices, 4, 0, 0, &device)); ++i) Sleep(100);
    for (u32 flow = 0; flow < 2; ++flow) {
        void *one = 0, *all = 0;
        u32 n = 0;
        e = CALL(devices, 4, flow, 0, &one);
        say("%s: default %x", kFlow[flow], e);
        if (!CALL(devices, 3, flow, 15, &all)) CALL(all, 3, &n);
        say(", %d of all states\n", n);
        if (one) show(one);
    }
    ExitProcess(0);
}
