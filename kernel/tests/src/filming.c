// A film that is made, as Camera makes its videos: Media Foundation's writer looks for the encoder itself. Then what is in the file.
//   filming.exe [windows]
// With POCKETNT_VIDEO=pattern each piece in the file has the first and the last value of the light and of the colours of its picture,
// so it shows whether each came as it was given. With POCKETNT_VIDEO=refused the phone cannot encode, and Windows' own encoder
// does it: "windows" says so.
// link: kernelbase.dll combase.dll mfplat.dll mfreadwrite.dll
#include "test.h"

IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 MFStartup(u32, u32);
IMPORT i32 MFCreateMediaType(void**);
IMPORT i32 MFCreateSample(void**);
IMPORT i32 MFCreateMemoryBuffer(u32, void**);
IMPORT i32 MFCreate2DMediaBuffer(u32, u32, u32, i32, void**);
IMPORT i32 MFCreateSinkWriterFromURL(const u16*, void*, void*, void**);
IMPORT i32 MFCreateSourceReaderFromURL(const u16*, void*, void**);
IMPORT u16* GetCommandLineW(void);
IMPORT void Sleep(u32);

// Media Foundation's objects, by the places of their methods.
#define CALL(o, n, ...) ((i32 (*)(void*, ...))(*(void***)(o))[n])(o, ##__VA_ARGS__)
enum { Release = 2, GetU64 = 8, GetBlobSize = 14, SetU32 = 21, SetU64 = 22, SetGuid = 24 };
#define MEDIA(a) {a, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}}
static const GUID kMajor = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID kSub = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID kSize = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID kRate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID kBits = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID kInterlace = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID kGap = {0xc16eb52b, 0x73a1, 0x476f, {0x8d, 0x62, 0x83, 0x9d, 0x6a, 0x02, 0x06, 0x52}};
static const GUID kSets = {0x3c036de7, 0x3ad0, 0x4c9e, {0x92, 0x16, 0xee, 0x6d, 0x6a, 0xc2, 0x1c, 0xb3}};
static const GUID kClean = {0x9cdf01d8, 0xa0f0, 0x43ba, {0xb0, 0x77, 0xea, 0xa0, 0x6c, 0xbd, 0x72, 0x8a}};
static const GUID kVideo = MEDIA(0x73646976), kH264 = MEDIA(0x34363248), kNv12 = MEDIA(0x3231564e);
static const GUID kNothing;
static const GUID kTransform = {0xbf94c121, 0x5b05, 0x4e6f, {0x80, 0x00, 0xba, 0x59, 0x89, 0x61, 0x41, 0x4d}};
static const GUID kCodec = {0x901db4c7, 0x31ce, 0x41a2, {0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda}};
static const GUID k2DBuffer = {0x7dc9d5f9, 0x9ed9, 0x44ec, {0x9b, 0xbf, 0x06, 0x00, 0xbb, 0x58, 0x9f, 0xbb}};
static const GUID kKeyNow = {0x398c1b98, 0x8353, 0x475a, {0x9e, 0xf2, 0x8f, 0x26, 0x5d, 0x26, 0x03, 0x45}};
enum { Video = 0xFFFFFFFC, Step = 400000 };

static void* type_of(const GUID* format, u32 width, u32 height) {
    void* t = 0;
    MFCreateMediaType(&t);
    CALL(t, SetGuid, &kMajor, &kVideo);
    CALL(t, SetGuid, &kSub, format);
    CALL(t, SetU64, &kSize, (u64)width << 32 | height);
    CALL(t, SetU64, &kRate, (u64)25 << 32 | 1);
    CALL(t, SetU32, &kInterlace, 2);
    return t;
}
static u8 light(int n) { return (u8)(17 + n); }
static u8 blue(int n) { return (u8)(100 + n); }
static u8 red(int n) { return (u8)(180 - n); }

// One picture. With gaps between the rows it is in a buffer that knows its rows.
static void* picture(int n, u32 width, u32 height, int gaps) {
    void *sample = 0, *buffer = 0, *rows = 0;
    u8* at = 0;
    i32 pitch = (i32)width;
    MFCreateSample(&sample);
    if (gaps) {
        MFCreate2DMediaBuffer(width, height, 0x3231564e, 0, &buffer);
        CALL(buffer, 0, &k2DBuffer, &rows);
        CALL(rows, 3, &at, &pitch);
    } else {
        MFCreateMemoryBuffer(width * height * 3 / 2, &buffer);
        CALL(buffer, 3, &at, (void*)0, (void*)0);
    }
    if (!n && gaps) say("  rows with gaps: %d\n", pitch > (i32)width);
    for (u32 y = 0; y < height * 3 / 2; ++y) {
        u8* row = at + (u64)y * (u32)pitch;
        for (u32 x = 0; x < width; ++x) row[x] = y < height ? light(n) : x % 2 ? red(n) : blue(n);
        for (u32 x = width; x < (u32)pitch; ++x) row[x] = 0;
    }
    if (gaps) CALL(rows, 4), CALL(rows, Release);
    else CALL(buffer, 4);
    CALL(buffer, 6, width * height * 3 / 2);
    CALL(sample, 42, buffer);
    CALL(sample, 36, (u64)n * Step);
    CALL(sample, 38, (u64)Step);
    CALL(buffer, Release);
    return sample;
}

static void make(const u16* file, u32 width, u32 height, int count, int gaps) {
    void *writer = 0, *out = type_of(&kH264, width, height), *in = type_of(&kNv12, width, height), *codec = 0, *transform = 0, *now = 0;
    u32 stream = 9, sets = 0;
    say("%d pictures of %d x %d: %x", count, width, height, MFCreateSinkWriterFromURL(file, 0, 0, &writer));
    CALL(out, SetU32, &kBits, 4000000);
    CALL(out, SetU32, &kGap, 10);
    i32 e = CALL(writer, 3, out, &stream);
    say(", %x", e);
    e = CALL(writer, 4, stream, in, (void*)0);
    say(", an encoder: %x\n", e);
    if (e < 0) ExitProcess(1);
    CALL(writer, 12, stream, &kNothing, &kCodec, &codec);
    if (CALL(writer, 12, stream, &kNothing, &kTransform, &transform) >= 0 && CALL(transform, 18, 0, &now) >= 0) CALL(now, GetBlobSize, &kSets, &sets);
    say("  %s encoder, the parameter sets are %s\n", sets == 39 ? "the phone's" : "another", sets ? "there" : "missing");
    e = CALL(writer, 5);
    int bad = 0;
    for (int n = 0; n < count; ++n) {
        struct { u16 kind, no[3]; u64 value, more; } one = {19, {0}, 1, 0};  // VT_UI4
        if (n == 15) Sleep(300), say("  one to begin at: %x\n", codec ? CALL(codec, 9, &kKeyNow, &one) : -1);  // the writer has had those before
        void* s = picture(n, width, height, gaps);
        bad += CALL(writer, 6, stream, s) < 0;
        CALL(s, Release);
    }
    say("  begun: %x, not taken: %d", e, bad);
    say(", the end: %x\n", CALL(writer, 11));
    if (now) CALL(now, Release);
    if (transform) CALL(transform, Release);
    if (codec) CALL(codec, Release);
    CALL(writer, Release);
}

// The pieces as they are in the file.
static void look(const u16* file, int ours) {
    void *reader = 0, *now = 0;
    u64 size = 0;
    say("  in the file: %x", MFCreateSourceReaderFromURL(file, 0, &reader));
    if (!reader) ExitProcess(1);
    if (CALL(reader, 6, Video, &now) >= 0) CALL(now, GetU64, &kSize, &size);
    int pieces = 0, times = 0, other = 0;
    say(", %d x %d; to begin at:", (u32)(size >> 32), (u32)size);
    for (;;) {
        u32 stream = 0, flags = 0, key = 0, bytes = 0;
        u64 time = 0;
        void *sample = 0, *buffer = 0;
        u8* data = 0;
        if (CALL(reader, 9, Video, 0, &stream, &flags, &time, &sample) < 0 || flags & 3) break;
        if (!sample) continue;
        CALL(sample, 7, &kClean, &key);
        if (key) say(" %d", pieces);
        const i64 late = (i64)time - (i64)pieces * Step;
        times += late < -1000 || late > 1000;
        if (CALL(sample, 41, &buffer) >= 0 && CALL(buffer, 3, &data, (void*)0, &bytes) >= 0) {
            const u8* p = data + bytes - 200;
            if (ours) other += bytes < 200 || p[4] != (key ? 0x65 : 0x41) || p[5] != light(pieces) || p[6] != light(pieces) || p[7] != blue(pieces) || p[8] != red(pieces) || p[199] != 0x55;
            CALL(buffer, 4);
        }
        if (buffer) CALL(buffer, Release);
        CALL(sample, Release);
        ++pieces;
    }
    say("\n  %d pieces, at another time: %d, of another picture: %d\n", pieces, times, other);
    CALL(reader, Release);
}

void start(void) {
    static const u16 kFile[] = u"C:\\t\\made.mp4";
    const u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    const int ours = *line != 'w';  // "windows": its own encoder
    CoInitializeEx(0, 0);
    MFStartup(0x20070, 0);
    make(kFile, 1920, 1080, ours ? 30 : 8, 0);
    look(kFile, ours);
    if (ours) {
        make(kFile, 1000, 600, 12, 1);
        look(kFile, 1);
    }
    ExitProcess(0);
}
