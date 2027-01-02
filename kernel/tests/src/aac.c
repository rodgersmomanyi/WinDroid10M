// AAC sound with the transforms in pntaac.dll (driver/aac): the decoder, the ReMuxer (ADTS <-> raw), a recording as Voice Recorder
// makes it, and broken input.
//   aac.exe [seconds [seed]]     with seconds only the broken input, for that long
// The buffers of the broken part end where memory ends, so a read or a write behind them ends the program.
// link: kernelbase.dll combase.dll mfplat.dll mfreadwrite.dll
#include "test.h"
#include "aac_tone.h"

IMPORT i32 CoInitializeEx(void*, u32);
IMPORT i32 CoCreateInstance(const GUID*, void*, u32, const GUID*, void**);
IMPORT i32 MFStartup(u32, u32);
IMPORT i32 MFCreateMediaType(void**);
IMPORT i32 MFCreateSample(void**);
IMPORT i32 MFCreateMemoryBuffer(u32, void**);
IMPORT i32 MFTEnumEx(GUID, u32, const void*, const void*, void***, u32*);
IMPORT i32 MFCreateSinkWriterFromURL(const u16*, void*, void*, void**);
IMPORT i32 MFCreateSourceReaderFromURL(const u16*, void*, void**);
IMPORT u16* GetCommandLineW(void);
IMPORT void* AddVectoredExceptionHandler(u32, void*);
IMPORT void* VirtualAlloc(void*, __SIZE_TYPE__, u32, u32);
IMPORT int VirtualProtect(void*, __SIZE_TYPE__, u32, u32*);
IMPORT i32 RegOpenKeyExW(void*, const u16*, u32, u32, void**);
IMPORT i32 RegQueryValueExW(void*, const u16*, u32*, u32*, void*, u32*);
IMPORT int GetModuleHandleExW(u32, const void*, void**);
IMPORT u32 GetModuleFileNameW(void*, u16*, u32);
IMPORT void* GetProcAddress(void*, const char*);

#define CALL(o, n, ...) ((i32 (*)(void*, ...))(*(void***)(o))[n])(o, ##__VA_ARGS__)
enum { Release = 2, GetU32 = 7, GetGuid = 10, GetBlobSize = 14, SetU32 = 21, SetGuid = 24, SetBlob = 26 };
enum { Stream = 0xFFFFFFFD, MoreInput = (i32)0xC00D6D72 };
#define MEDIA(a) {a, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}}
static const GUID kMajor = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID kSub = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID kChannels = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
static const GUID kHz = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
static const GUID kBytesASecond = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
static const GUID kAlign = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
static const GUID kBits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
static const GUID kUserData = {0xb6bc765f, 0x4c3b, 0x40a4, {0xbd, 0x51, 0x25, 0x35, 0xb6, 0x6f, 0xe0, 0x9d}};
static const GUID kPayload = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};
static const GUID kDecoders = {0x9ea73fb4, 0xef7a, 0x4559, {0x8d, 0x5d, 0x71, 0x9d, 0x8f, 0x04, 0x26, 0xc7}};
static const GUID kClassOf = {0x6821c42b, 0x65a4, 0x4e82, {0x99, 0xbc, 0x9a, 0x88, 0x20, 0x5e, 0xcd, 0x0c}};
static const GUID kTransform = {0xbf94c121, 0x5b05, 0x4e6f, {0x80, 0x00, 0xba, 0x59, 0x89, 0x61, 0x41, 0x4d}};
static const GUID kBuffer = {0x045fa593, 0x8799, 0x42b8, {0xbc, 0x8d, 0x89, 0x68, 0xc6, 0x45, 0x35, 0x07}};
static const GUID kUnknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID kNothing;
static const GUID kAudio = MEDIA(0x73647561), kAac = MEDIA(0x1610), kRawAac = MEDIA(0xff), kAdts = MEDIA(0x1600), kPcm = MEDIA(1), kFloat = MEDIA(3);
static const GUID kDecoder = {0x8c6d1e2a, 0x4f3b, 0x4a79, {0x9e, 0x51, 0x2d, 0x7a, 0x0c, 0x8b, 0x6e, 0x41}};
static const GUID kReMuxer = {0xbba922ed, 0x0ab7, 0x40a7, {0x9e, 0x69, 0x49, 0x59, 0x84, 0x86, 0x6a, 0x23}};

static u8 heap[1 << 20];
static u8 raw[4096], adts[4096];
static u32 rawAt[64], frames;  // where each frame in `raw` begins, and one more

static i32 class_of(const char* what, const u16* path) {
    void* key = 0;
    u16 name[128] = {0};
    u32 size = sizeof name - 2;
    i32 e = RegOpenKeyExW((void*)(__INTPTR_TYPE__)(i32)0x80000002, path, 0, 0x20019, &key);
    if (!e) e = RegQueryValueExW(key, 0, 0, 0, name, &size);
    say("%s: %d %S\n", what, e, name);
    return e;
}

// Broken input that gets through says where.
typedef struct Fault { u32 code, flags; struct Fault* next; u8* at; } Fault;
static i32 fell(Fault** info) {
    if ((*info)->code >> 28 != 0xc) return 0;
    void* module = 0;
    u16 path[260] = {0};
    GetModuleHandleExW(6, (*info)->at, &module);
    if (module) GetModuleFileNameW(module, path, 259);
    say("exception %x at %S + %x\n", (*info)->code, path, (u32)((*info)->at - (u8*)module));
    ExitProcess(1);
    return 0;
}

// The file that an object's code is in.
static void file_of(const char* what, void* object) {
    void* module = 0;
    u16 path[260] = {0};
    if (object) GetModuleHandleExW(6, **(void***)object, &module);  // by address, without a reference
    if (module) GetModuleFileNameW(module, path, 259);
    const u16* name = path;
    for (const u16* p = path; *p; ++p)
        if (*p == '\\') name = p + 1;
    say("%s: %S\n", what, name);
}

static void* type_of(const GUID* format, u32 hz, u32 channels) {
    void* t = 0;
    MFCreateMediaType(&t);
    CALL(t, SetGuid, &kMajor, &kAudio);
    CALL(t, SetGuid, &kSub, format);
    CALL(t, SetU32, &kHz, hz);
    CALL(t, SetU32, &kChannels, channels);
    return t;
}
static void* pcm(u32 hz, u32 channels) {
    void* t = type_of(&kPcm, hz, channels);
    CALL(t, SetU32, &kBits, 16);
    CALL(t, SetU32, &kAlign, 2 * channels);
    CALL(t, SetU32, &kBytesASecond, 2 * channels * hz);
    return t;
}
static u32 number(void* type, const GUID* name) {
    u32 v = 0;
    return CALL(type, GetU32, name, &v) < 0 ? 0xFFFFFFFF : v;
}

static void* sample_of(const void* data, u32 size, i64 time) {
    void *sample = 0, *buffer = 0;
    u8* at = 0;
    MFCreateSample(&sample);
    MFCreateMemoryBuffer(size, &buffer);
    CALL(buffer, 3, &at, 0, 0);
    memcpy(at, data, size);
    CALL(buffer, 4);
    CALL(buffer, 6, size);
    CALL(sample, 42, buffer);
    CALL(buffer, Release);
    CALL(sample, 36, time);
    return sample;
}

typedef struct { u32 id; void* sample; u32 status; void* events; } Output;

// What a transform has ready, behind what is in `to` already. The number of samples; `ends` gets the place behind each.
static u32 take(void* t, u8* to, u32* size, u32 most, u32* ends) {
    u32 n = 0;
    for (;; ++n) {
        Output o = {0};
        u32 status = 0;
        i32 e = CALL(t, 25, 0, 1, &o, &status);
        if (e < 0) { if (e != MoreInput) say("  ProcessOutput: %x\n", e); return n; }
        void* buffer = 0;
        u8* at = 0;
        u32 bytes = 0;
        CALL(o.sample, 41, &buffer);
        CALL(buffer, 3, &at, 0, &bytes);
        if (*size + bytes <= most) memcpy(to + *size, at, bytes), *size += bytes;
        CALL(buffer, 4);
        CALL(buffer, Release);
        CALL(o.sample, Release);
        if (ends) *ends++ = *size;
    }
}
static u32 give(void* t, const u8* data, u32 size, i64 time) {
    void* sample = sample_of(data, size, time);
    const i32 e = CALL(t, 24, 0, sample, 0);
    CALL(sample, Release);
    if (e < 0) say("  ProcessInput: %x\n", e);
    return e >= 0;
}

// The tone in the middle half, in steps that rounding does not reach.
static void hear(const char* what, const u8* data, u32 size, u32 hz, u32 channels, int real) {
    const u32 n = size / channels / (real ? 4 : 2);
    i32 last = 0, peak = 0, up = 0;
    for (u32 i = n / 4; i < n / 4 * 3; ++i) {
        const i32 v = real ? (i32)(((const float*)data)[i * channels] * 32768.0f) : ((const i16*)data)[i * channels];
        if (last < 0 && v >= 0) ++up;
        if (v > peak) peak = v;
        last = v;
    }
    const u32 part = n / 4 * 2;
    say("%s: %d ms at %d Hz, %d channels, the tone %d Hz, its peak %d\n", what, n * 1000 / hz, hz, channels, part ? ((u32)up * hz / part + 10) / 20 * 20 : 0, (peak + 250) / 500 * 500);
}

static void* make(const GUID* id) {
    void* t = 0;
    const i32 e = CoCreateInstance(id, 0, 1, &kTransform, &t);
    if (e < 0) say("CoCreateInstance: %x\n", e);
    return t;
}
// The transform's own offer with this format and, for AAC, this payload.
static void* offer(void* t, const GUID* format, i32 payload) {
    for (u32 i = 0;; ++i) {
        void* type = 0;
        GUID sub;
        if (CALL(t, 14, 0, i, &type) < 0) return 0;
        CALL(type, GetGuid, &kSub, &sub);
        if (sub.a == format->a && (payload < 0 || number(type, &kPayload) == (u32)payload)) return type;
        CALL(type, Release);
    }
}

static void* refused;  // a type to ask for before the sound: it must leave the decoder as it is
static void decode(const char* what, void* in, const GUID* format, int as_frames) {
    void* t = make(&kDecoder);
    if (!t) return;
    i32 e = CALL(t, 15, 0, in, 0);
    void* out = e < 0 ? 0 : offer(t, format, -1);
    if (e < 0 || !out || (e = CALL(t, 16, 0, out, 0)) < 0) { say("%s: %x\n", what, e); return; }
    if (refused) {
        e = CALL(t, 15, 0, refused, 1);
        say("a type it has no decoder for: %x when asked, %x when set\n", e, CALL(t, 15, 0, refused, 0));
    }
    u32 size = 0;
    if (as_frames) {
        for (u32 i = 0; i < frames; ++i) give(t, raw + rawAt[i], rawAt[i + 1] - rawAt[i], i * 464399), take(t, heap, &size, sizeof heap, 0);
    } else {
        for (u32 at = 0; at < sizeof kTone; at += 100) give(t, kTone + at, sizeof kTone - at < 100 ? sizeof kTone - at : 100, 0), take(t, heap, &size, sizeof heap, 0);
    }
    CALL(t, 23, 1, 0);  // drain
    take(t, heap, &size, sizeof heap, 0);
    hear(what, heap, size, number(out, &kHz), number(out, &kChannels), format == &kFloat);
    CALL(out, Release);
    CALL(t, Release);
}

static void remux(void) {
    // ADTS -> raw, in pieces that are not the frames
    void *t = make(&kReMuxer), *in = type_of(&kAac, 22050, 1);
    if (!t) return;
    file_of("the ReMuxer's file", t);
    CALL(in, SetU32, &kPayload, 1);
    i32 e = CALL(t, 15, 0, in, 0);
    void* type = offer(t, &kAac, 0);
    if (e < 0 || !type || (e = CALL(t, 16, 0, type, 0)) < 0) { say("ADTS to raw: %x\n", e); return; }
    u32 size = 0, blob = 0;
    for (u32 at = 0; at < sizeof kTone; at += 100) give(t, kTone + at, sizeof kTone - at < 100 ? sizeof kTone - at : 100, 0), frames += take(t, raw, &size, sizeof raw, rawAt + 1 + frames);
    CALL(type, GetBlobSize, &kUserData, &blob);
    say("ADTS to raw: %d frames of together %d bytes from %d; %d Hz, %d channels, payload %d, user data of %d\n", frames, size, (i32)sizeof kTone, number(type, &kHz), number(type, &kChannels), number(type, &kPayload), blob);
    CALL(t, Release);
    decode("those frames", type, &kPcm, 1);
    // and back, with the type that came out
    t = make(&kReMuxer);
    e = CALL(t, 15, 0, type, 0);
    void* back = offer(t, &kAac, 1);
    if (e < 0 || !back || (e = CALL(t, 16, 0, back, 0)) < 0) { say("raw to ADTS: %x\n", e); return; }
    u32 total = 0, ends[64], n = 0, same = 0;
    for (u32 i = 0; i < frames; ++i) give(t, raw + rawAt[i], rawAt[i + 1] - rawAt[i], 0), n += take(t, adts, &total, sizeof adts, ends + n);
    for (u32 i = 0, at = 0; i < n; at = ends[i++]) {
        const u32 length = (u32)(adts[at + 3] & 3) << 11 | (u32)adts[at + 4] << 3 | adts[at + 5] >> 5, bytes = rawAt[i + 1] - rawAt[i];
        int ok = adts[at] == 0xff && (adts[at + 1] & 0xf6) == 0xf0 && length == ends[i] - at && length == bytes + 7 && (adts[at + 2] >> 2 & 15) == 7 && ((adts[at + 2] & 1) << 2 | adts[at + 3] >> 6) == 1;
        for (u32 k = 0; ok && k < bytes; ++k) ok = adts[at + 7 + k] == raw[rawAt[i] + k];
        same += (u32)ok;
    }
    say("raw to ADTS: %d frames, %d of them with a right header and the same content; payload %d\n", n, same, number(back, &kPayload));
    CALL(t, Release);
}

// Seven changed bytes with which FAAD2 as released divides by nought (fixed.h, ps_dec.c): on ARM32 that ended the program.
static void divided(void) {
    static const u16 kChanged[7][2] = {{85, 0x61}, {198, 0xac}, {238, 0xfc}, {253, 0x7f}, {255, 0x96}, {258, 0xb2}, {260, 0x28}};
    u8 before[sizeof raw];
    void* in = type_of(&kRawAac, 22050, 1);
    memcpy(before, raw, sizeof raw);
    for (u32 i = 0; i < 7; ++i) raw[kChanged[i][0]] = (u8)kChanged[i][1];
    decode("with an energy of nought", in, &kPcm, 1);
    memcpy(raw, before, sizeof raw);
    CALL(in, Release);
}

// A recording: PCM to an .m4a file by Media Foundation's writer, then read back through whatever decoder it finds.
static void record(void) {
    static const u16 path[] = u"C:\\t\\aac.m4a";
    static i16 block[960 * 2];
    void *writer = 0, *out = type_of(&kAac, 48000, 2), *in = pcm(48000, 2);
    u32 stream = 0;
    CALL(out, SetU32, &kBits, 16);
    CALL(out, SetU32, &kBytesASecond, 16000);
    i32 e = MFCreateSinkWriterFromURL(path, 0, 0, &writer);
    if (e >= 0) e = CALL(writer, 3, out, &stream);
    if (e >= 0) e = CALL(writer, 4, stream, in, 0);
    if (e >= 0) e = CALL(writer, 5);
    double a = 0, b = 8000 * 0.057564026959567284;  // a sine by its recurrence
    for (int n = 0; e >= 0 && n < 50; ++n) {
        for (int i = 0; i < 960; ++i) {
            const double c = 1.9966836332280566 * b - a;
            block[2 * i] = (i16)a, block[2 * i + 1] = (i16)(a / 2);
            a = b, b = c;
        }
        void* sample = sample_of(block, sizeof block, n * 200000ll);
        CALL(sample, 38, 200000ll);
        e = CALL(writer, 6, stream, sample);
        CALL(sample, Release);
    }
    if (e >= 0) e = CALL(writer, 11);
    say("a recording is written: %x\n", e);
    if (writer) CALL(writer, Release);
    if (e < 0) return;

    void *reader = 0, *type = 0, *decoder = 0;
    e = MFCreateSourceReaderFromURL(path, 0, &reader);
    void* want = type_of(&kPcm, 48000, 2);
    if (e >= 0) e = CALL(reader, 7, Stream, 0, want);
    if (e >= 0) e = CALL(reader, 6, Stream, &type);
    say("it is opened: %x\n", e);
    if (e < 0) return;
    CALL(reader, 11, Stream, &kNothing, &kTransform, &decoder);
    file_of("its decoder's file", decoder);
    u32 size = 0;
    for (;;) {
        void *sample = 0, *buffer = 0;
        u32 index = 0, flags = 0, bytes = 0;
        i64 time = 0;
        u8* at = 0;
        e = CALL(reader, 9, Stream, 0, &index, &flags, &time, &sample);
        if (e < 0 || !sample) { if (e < 0) say("  ReadSample: %x\n", e); if (e < 0 || flags & 2) break; continue; }
        CALL(sample, 41, &buffer);
        CALL(buffer, 3, &at, 0, &bytes);
        if (size + bytes <= sizeof heap) memcpy(heap + size, at, bytes), size += bytes;
        CALL(buffer, 4);
        CALL(buffer, Release);
        CALL(sample, Release);
    }
    // the encoder's first and last frames may or may not be taken away: tenths of a second
    hear("it plays", heap, size > 180000 ? 180000 : size, number(type, &kHz), number(type, &kChannels), 0);
    say("its length in tenths of a second: %d\n", (i32)((size / 4 + 2400) / 4800));
    if (decoder) CALL(decoder, Release);
    CALL(reader, Release);
}

// A buffer that ends where memory ends.
enum { Room = 0x10000 };
typedef struct { void** v; i32 refs; u8* end; u32 length, most; i32 locks; } Edge;
static i32 edge_query(Edge* b, const GUID* id, void** out) {
    int known = 1, plain = 1;
    for (int i = 0; i < (int)sizeof(GUID); ++i) known &= ((const u8*)id)[i] == ((const u8*)&kBuffer)[i], plain &= ((const u8*)id)[i] == ((const u8*)&kUnknown)[i];
    *out = known || plain ? b : 0;
    if (*out) ++b->refs;
    return *out ? 0 : (i32)0x80004002;
}
static u32 edge_add(Edge* b) { return (u32)++b->refs; }
static u32 edge_release(Edge* b) { return (u32)--b->refs; }
static i32 edge_lock(Edge* b, u8** at, u32* most, u32* length) {
    ++b->locks;
    *at = b->end - b->most;
    if (most) *most = b->most;
    if (length) *length = b->length;
    return 0;
}
static i32 edge_unlock(Edge* b) { --b->locks; return 0; }
static i32 edge_length(Edge* b, u32* n) { *n = b->length; return 0; }
static i32 edge_set(Edge* b, u32 n) { if (n > b->most) return (i32)0x80070057; b->length = n; return 0; }
static i32 edge_most(Edge* b, u32* n) { *n = b->most; return 0; }
static void* kEdge[] = {edge_query, edge_add, edge_release, edge_lock, edge_unlock, edge_length, edge_set, edge_most};

static u8* edge_memory(void) {
    u32 old;
    u8* p = VirtualAlloc(0, Room + 0x1000, 0x3000, 4);
    VirtualProtect(p + Room, 0x1000, 1, &old);
    return p + Room;
}
static u32 dice = 78;
static u32 any(u32 n) { dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5; return dice % n; }

static void broken(u32 rounds, u32 seconds) {
    static const u32 kRates[] = {8000, 22050, 24000, 44100, 48000, 96000, 0, 7};
    static u8 bytes[sizeof kTone];
    Edge in = {kEdge, 1, edge_memory(), 0, 0, 0}, out = {kEdge, 1, edge_memory(), 0, 0, 0};
    u32 made = 0, ready = 0, given = 0, taken = 0, wrong = 0, slowest = 0;
    const u32 began = GetTickCount();
    for (u32 round = 0; seconds ? GetTickCount() - began < seconds * 1000 : round < rounds; ++round) {
        const u32 from = GetTickCount();
        void* t = make(any(4) ? &kDecoder : &kReMuxer);
        if (!t) return;
        ++made;
        for (u32 again = 1 + any(2); again--;) {
            const GUID* formats[] = {&kAac, &kAac, &kAac, &kRawAac, &kAdts};
            const int whole = any(3) == 0;  // raw frames; else a stream of bytes
            void* type = type_of(formats[any(5)], any(5) ? 22050 : kRates[any(8)], any(5) ? 1 : any(10));
            if (any(4)) CALL(type, SetU32, &kPayload, any(8) ? (u32)!whole : any(5));
            if (any(3) == 0) {
                u8 user[80];
                for (u32 i = 0; i < sizeof user; ++i) user[i] = any(3) ? 0 : (u8)any(256);
                if (any(2)) user[12] = 0x13, user[13] = 0x88;  // AAC-LC, 22050 Hz, one channel
                CALL(type, SetBlob, &kUserData, user, any(2) ? 14 : any(sizeof user));
            }
            const i32 e = CALL(t, 15, 0, type, 0);
            CALL(type, Release);
            type = 0;
            if (e >= 0 && CALL(t, 14, 0, any(2), &type) >= 0) ready += CALL(t, 16, 0, type, 0) >= 0, CALL(type, Release);

            memcpy(bytes, kTone, sizeof bytes);
            for (u32 n = any(3) ? any(40) : 0; n--;) {
                u8* p = bytes + any(sizeof bytes);
                switch (any(4)) { case 0: *p = (u8)any(256); break; case 1: *p ^= (u8)(1 << any(8)); break; case 2: *p = 0xff; break; default: *p = 0; }
            }
            for (u32 at = 0, i = 0; at < sizeof bytes && i < 60; ++i) {
                const u32 left = sizeof bytes - at;
                const u8* data = bytes + at;
                u32 n = 1 + any(any(3) ? 300 : 9);
                if (whole) data = raw + rawAt[i % frames], n = rawAt[i % frames + 1] - rawAt[i % frames], n -= any(4) ? 0 : any(n);
                else if (n > left) n = left;
                if (any(30) == 0) n = 0;
                at += n;
                in.most = n + (any(3) ? 0 : any(50));
                in.length = n;
                memcpy(in.end - in.most, data, n);
                if (n && any(6) == 0) (in.end - in.most)[any(n)] ^= (u8)(1 << any(8));
                void* sample = 0;
                MFCreateSample(&sample);
                CALL(sample, 42, &in);
                if (any(2)) CALL(sample, 36, (i64)i * 464399);
                given += CALL(t, 24, 0, sample, 0) >= 0;
                CALL(sample, Release);
                for (u32 k = 0; any(8) && k < 400; ++k) {
                    Output o = {0};
                    u32 status = 0;
                    void* own = 0;
                    if (any(2)) {
                        MFCreateSample(&own);
                        out.most = any(4) ? 8192 : any(6000), out.length = 0;
                        if (any(9)) CALL(own, 42, &out);
                        o.sample = own;
                    }
                    const i32 r = CALL(t, 25, 0, 1, &o, &status);
                    if (r >= 0 && own && out.length > out.most) ++wrong;
                    if (r >= 0 && !own && o.sample) CALL(o.sample, Release);
                    if (own) CALL(own, Release);
                    if (r < 0 && (r == MoreInput || !own)) break;
                    taken += r >= 0;
                }
                if (any(50) == 0) CALL(t, 23, any(2), 0);
            }
        }
        CALL(t, Release);
        if (in.refs != 1 || out.refs != 1 || in.locks || out.locks) ++wrong, in.refs = out.refs = 1, in.locks = out.locks = 0;
        const u32 took = GetTickCount() - from;
        if (took > slowest) slowest = took;
    }
    if (seconds) say("%d ms: ", GetTickCount() - began);
    say("broken input: %d transforms, %d times ready, %d samples in, %d out; buffers left locked or held: %d\n", made, ready, given, taken, wrong);
    if (seconds) say("the slowest %d ms\n", slowest);
}

// Eight megabytes of frames that hold nothing.
static void empty(const GUID* id, const char* what) {
    static const u8 kFrame[7] = {0xff, 0xf1, 0x5c, 0x40, 0x00, 0xff, 0xfc};
    enum { Size = 7 * 1150000 };
    u8* data = VirtualAlloc(0, Size, 0x3000, 4);
    for (u32 i = 0; i < Size; i += 7) memcpy(data + i, kFrame, 7);
    void *t = make(id), *in = type_of(&kAac, 22050, 1), *type = 0;
    if (!t) return;
    CALL(in, SetU32, &kPayload, 1);
    CALL(t, 15, 0, in, 0);
    CALL(t, 14, 0, 0, &type);
    const i32 e = CALL(t, 16, 0, type, 0);
    const u32 began = GetTickCount();
    u32 size = 0;
    give(t, data, Size, 0);
    const u32 n = take(t, heap, &size, sizeof heap, 0), took = GetTickCount() - began;
    say("%s and 8 MB of empty frames: %x, %d samples, %s\n", what, e, n, took < 3000 ? "in time" : "too slow");
    CALL(type, Release);
    CALL(in, Release);
    CALL(t, Release);
}

static u32 argument(u16** line) {
    u32 v = 0;
    while (**line && **line != ' ') ++*line;
    while (**line == ' ') ++*line;
    for (const u16* p = *line; *p >= '0' && *p <= '9'; ++p) v = v * 10 + (*p - '0');
    return v;
}

void start(void) {
    u16* line = GetCommandLineW();
    const u32 seconds = argument(&line), seed = argument(&line);
    AddVectoredExceptionHandler(1, fell);
    CoInitializeEx(0, 0);
    MFStartup(0x20070, 0);
    if (!seconds) {
        const i32 missing = class_of("the decoder's class", u"SOFTWARE\\Classes\\CLSID\\{8C6D1E2A-4F3B-4A79-9E51-2D7A0C8B6E41}\\InprocServer32");
        class_of("the ReMuxer's class", u"SOFTWARE\\Classes\\CLSID\\{BBA922ED-0AB7-40A7-9E69-495984866A23}\\InprocServer32");
        class_of("Windows' decoder's class", u"SOFTWARE\\Classes\\CLSID\\{32D186A7-218F-4C75-8876-DD77273A8999}\\InprocServer32");
        if (missing) say("an image without pntaac.dll: nothing to test\n"), ExitProcess(0);
        const GUID of[2] = {kAudio, kAac};
        void** found = 0;
        u32 n = 0;
        i32 e = MFTEnumEx(kDecoders, 0x41, of, 0, &found, &n);
        say("decoders for AAC: %x,", e);
        for (u32 i = 0; i < n; ++i) {
            GUID id = {0};
            CALL(found[i], GetGuid, &kClassOf, &id);
            say(" %x", id.a);
        }
        say("\n");
        void* in = type_of(&kAac, 22050, 1);
        CALL(in, SetU32, &kPayload, 1);
        decode("ADTS to PCM", in, &kPcm, 0);
        decode("ADTS to float", in, &kFloat, 0);
        const u8 ssr[2] = {0x1b, 0x88};  // AAC with a scalable sampling rate, 22050 Hz, mono
        refused = type_of(&kRawAac, 22050, 1);
        CALL(refused, SetBlob, &kUserData, ssr, sizeof ssr);
        decode("the sound after it", in, &kPcm, 0);
        CALL(refused, Release);
        refused = 0;
    }
    remux();
    if (!seconds) {
        divided();
        record();
        empty(&kDecoder, "the decoder");
        empty(&kReMuxer, "the ReMuxer");
    }
    if (seed) dice = seed;
    broken(150, seconds);
    void* module = 0;
    GetModuleHandleExW(2, u"pntaac.dll", &module);
    i32 (*unload)(void) = module ? (i32 (*)(void))GetProcAddress(module, "DllCanUnloadNow") : 0;
    say("objects left: %d\n", unload ? unload() : -1);
    ExitProcess(0);
}
