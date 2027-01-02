// A film from a file, as Photos and Movies & TV get theirs: Media Foundation looks for the decoder itself. Then a jump in it.
//   movie.exe FILE
// With the film that movie.py makes and POCKETNT_VIDEO=pattern each picture is grey, the first 17, the next 18 and so on, and
// anew from 17 after a jump. With any other film the greys mean nothing.
// link: kernelbase.dll combase.dll mfplat.dll mfreadwrite.dll
#include "test.h"

IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 MFStartup(u32, u32);
IMPORT i32 MFCreateMediaType(void**);
IMPORT i32 MFCreateSourceReaderFromURL(const u16*, void*, void**);
IMPORT u16* GetCommandLineW(void);

// Media Foundation's objects, by the places of their methods.
#define CALL(o, n, ...) ((i32 (*)(void*, ...))(*(void***)(o))[n])(o, ##__VA_ARGS__)
static const GUID kMajor = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID kSub = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID kSize = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID kVideo = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kNv12 = {0x3231564e, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kNothing;
static const GUID kQualityAdvise = {0xec15e2e9, 0xe36b, 0x4f7c, {0x87, 0x58, 0x77, 0xd4, 0x52, 0xef, 0x4c, 0xe7}};
enum { Video = 0xFFFFFFFC };

static void* open(const u16* line) {
    void *reader = 0, *type = 0, *now = 0;
    i32 e = MFCreateSourceReaderFromURL(line, 0, &reader);
    say("the file: %x\n", e);
    if (e < 0) ExitProcess(1);
    MFCreateMediaType(&type);
    CALL(type, 24, &kMajor, &kVideo);
    CALL(type, 24, &kSub, &kNv12);
    e = CALL(reader, 7, Video, (void*)0, type);
    say("a decoder for it: %x\n", e);
    if (e < 0) ExitProcess(1);
    u64 size = 0;
    if (CALL(reader, 6, Video, &now) >= 0) CALL(now, 8, &kSize, &size);
    say("  %d x %d\n", (u32)(size >> 32), (u32)size);
    return reader;
}

// Reads to the end.
static void look(void* reader, const char* from) {
    int pictures = 0, times = 0, greys = 0;
    u32 bytes = 0, first = 0, last = 0, grey = 0, flags = 0;
    i32 e = 0;
    for (;;) {
        u32 stream = 0;
        u64 time = 0;
        void *sample = 0, *buffer = 0;
        flags = 0;
        e = CALL(reader, 9, Video, 0, &stream, &flags, &time, &sample);
        if (e < 0 || flags & 3) break;
        if (!sample) continue;
        const u32 now = (u32)time / 10000;
        u8* data = 0;
        if (CALL(sample, 41, &buffer) >= 0 && CALL(buffer, 3, &data, (void*)0, &bytes) >= 0) {
            if (!pictures) first = now, grey = data[0];
            else times += now != last + 40, greys += data[0] != grey + 1;
            grey = data[0], last = now;
            CALL(buffer, 4);
        }
        if (buffer) CALL(buffer, 2);
        CALL(sample, 2);
        ++pictures;
    }
    say("  %s: %d pictures, times %d to %d, the last of %d bytes and with grey %d; not 40 later: %d, not the next grey: %d; the end: %x, %x\n", from, pictures, first, last, bytes,
        grey, times, greys, e, flags);
}

void start(void) {
    u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    CoInitializeEx(0, 0);
    MFStartup(0x20070, 0);
    void* reader = open(line);
    look(reader, "from the beginning");
    struct { u16 kind, no[3]; u64 value; u64 more; } to = {20, {0}, 5000000, 0};  // VT_I8, in 100 ns
    i32 e = CALL(reader, 8, &kNothing, &to);
    say("a jump to 500: %x\n", e);
    look(reader, "from there");
    // Windows wants less good pictures when it cannot draw them in time.
    void* advise = 0;
    e = CALL(reader, 11, Video, &kNothing, &kQualityAdvise, &advise);
    say("smaller pictures: %x", e < 0 ? e : CALL(advise, 4, 1));
    say("; the second drop mode: %x, the sixth: %x\n", e < 0 ? e : CALL(advise, 3, 2), e < 0 ? e : CALL(advise, 3, 6));
    to.value = 0;
    CALL(reader, 8, &kNothing, &to);
    look(reader, "one of three");
    // A player asks before it begins. Without the GPU it gets small ones at once, and there are no smaller ones.
    reader = open(line);
    e = CALL(reader, 11, Video, &kNothing, &kQualityAdvise, &advise);
    look(reader, "for a player");
    say("smaller pictures: %x\n", e < 0 ? e : CALL(advise, 4, 1));
    ExitProcess(0);
}
