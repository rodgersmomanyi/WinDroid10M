// Records two seconds from the microphone through Windows' audio engine. The kernel's test source (POCKETNT_MICROPHONE=steps,
// src/nt/microphone.cpp) counts: the left channel from 1 to 16000 and again, the right one is its negative. Says whether each
// frame came once. Silence before the first of them is no fault: until the source has begun the plugin gives that.
// link: kernelbase.dll combase.dll
#include "test.h"

IMPORT void Sleep(u32);
IMPORT u64 GetTickCount64(void);
IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);

static const GUID kEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID kIEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID kClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const GUID kCapture = {0xC8ADBD64, 0xE71E, 0x48A0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};

#pragma pack(push, 1)
typedef struct { u16 tag, channels; u32 rate, bytes; u16 block, bits, more; } Format;
#pragma pack(pop)
#define CALL(o, slot, ...) (((i32 (*)(void*, ...))(*(void***)(o))[slot])((o), ##__VA_ARGS__))
#define MUST(what, call) do { const i32 e_ = (call); if (e_ < 0) { say("%s: %x\n", what, e_); ExitProcess(1); } } while (0)

static i32 whole(float f) { return (i32)(f * 32768 + (f < 0 ? -0.5f : 0.5f)); }

void start(void) {
    CoInitializeEx(0, 0);
    void *devices = 0, *device = 0, *client = 0, *capture = 0;
    MUST("enumerator", CoCreateInstance(&kEnumerator, 0, 0x17, &kIEnumerator, &devices));
    i32 e = 0;
    for (int i = 0; i < 100 && (e = CALL(devices, 4, 1, 0, &device)); ++i) Sleep(100);
    MUST("default device", e);
    MUST("activate", CALL(device, 3, &kClient, 0x17, 0, &client));
    Format* mix = 0;
    for (int i = 0; i < 100 && (e = CALL(client, 8, &mix)) == (i32)0x88890010; ++i) Sleep(100);  // its service is still starting
    MUST("mix format", e);
    if (mix->bits != 32 || mix->channels != 2 || mix->rate != 48000) { say("%d channels, %d Hz, %d bits\n", mix->channels, mix->rate, mix->bits); ExitProcess(1); }
    MUST("initialize", CALL(client, 3, 0, 0, (u64)5000000, (u64)0, mix, 0));
    MUST("capture", CALL(client, 14, &kCapture, &capture));
    MUST("start", CALL(client, 10));
    const u64 begun = GetTickCount64();
    u32 heard = 0, lost = 0, uneven = 0, silent = 0, gaps = 0;
    i32 last = 0;
    while (heard < 96000 && GetTickCount64() - begun < 10000) {
        u8* data = 0;
        u32 n = 0, flags = 0;
        e = CALL(capture, 3, &data, &n, &flags, 0, 0);
        MUST("get buffer", e);
        if (!n) { Sleep(20); continue; }
        const float* f = (const float*)data;
        if (heard && flags & 1) ++gaps;
        for (u32 i = 0; i < n; ++i) {
            const i32 left = flags & 2 ? 0 : whole(f[2 * i]), right = flags & 2 ? 0 : whole(f[2 * i + 1]);
            if (!heard && !left) continue;
            if (!left) { ++silent; continue; }
            if (left != -right) ++uneven;
            if (heard && left != last % 16000 + 1) ++lost;
            last = left, ++heard;
        }
        MUST("release buffer", CALL(capture, 4, n));
    }
    const u32 took = (u32)(GetTickCount64() - begun);
    MUST("stop", CALL(client, 11));
    say("recorded %s, %d times not the next frame, %d uneven, %d silent, %d gaps, %s\n", heard < 96000 ? "TOO LITTLE" : "two seconds", lost, uneven, silent, gaps,
        took < 1900 ? "FASTER THAN THE CLOCK" : took > 3500 ? "TOO SLOWLY" : "in time");
    ExitProcess(0);
}
