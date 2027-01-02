// pntaac.dll: Media Foundation transforms for AAC sound, our own code around the FAAD2 decoder:
//   - {BBA922ED-0AB7-40A7-9E69-495984866A23}: the ReMuxer (ADTS <-> raw AAC). The class id is Microsoft's: ours stands in its place.
//   - {8C6D1E2A-4F3B-4A79-9E51-2D7A0C8B6E41}: the decoder, a class of our own beside Microsoft's, which Preferred names.
// Code from FAAD2 is copyright (c) Nero AG, www.nero.com (GPLv2+).
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mmreg.h>
#include <objbase.h>

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "adts.hpp"
#include "third_party/faad2/include/neaacdec.h"

extern "C" __declspec(dllimport) long NtDisplayString(void*);
extern "C" __declspec(dllimport) int __cdecl _vsnprintf(char*, size_t, const char*, va_list);

// Minimal CRT-free heap operators and C allocators for FAAD2 (linked with /nodefaultlib against kernelbase + ntdll).
void* operator new(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
void operator delete(void* p) noexcept {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}
void operator delete(void* p, size_t) noexcept {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

extern "C" {
void* __cdecl malloc(size_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void* __cdecl calloc(size_t cnt, size_t sz) {
    if (sz && cnt > SIZE_MAX / sz) return nullptr;
    const size_t total = cnt * sz;
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, total ? total : 1);
}
void* __cdecl realloc(void* p, size_t n) {
    if (!p) return malloc(n);
    if (!n) {
        HeapFree(GetProcessHeap(), 0, p);
        return nullptr;
    }
    return HeapReAlloc(GetProcessHeap(), 0, p, n);
}
void __cdecl free(void* p) {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}
void* __cdecl __acrt_iob_func(unsigned) { return nullptr; }
int __cdecl __stdio_common_vfprintf(unsigned long long, void*, const char*, void*, va_list) { return 0; }
#if !defined(_MSC_VER)
// GNU/MinGW targets (zig cc *-windows-gnu) emit direct fprintf calls from FAAD2's ps_dec.c/syntax.c.
int __cdecl fprintf(void*, const char*, ...) { return 0; }
#endif
}  // extern "C"

namespace {

volatile LONG g_objects = 0;

void say(const char* fmt, ...) {
    char s[256];
    va_list a;
    va_start(a, fmt);
    int n = _vsnprintf(s, sizeof s - 1, fmt, a);
    va_end(a);
    if (n <= 0) return;
    if (n >= int(sizeof s)) n = int(sizeof s) - 1;
    wchar_t w[256];
    for (int i = 0; i < n; ++i) w[i] = static_cast<unsigned char>(s[i]);
    struct {
        USHORT len, max;
        wchar_t* buf;
    } u{USHORT(n * 2), USHORT(n * 2), w};
    NtDisplayString(&u);
}

// Well-known GUIDs (verified against Windows SDK 10.0.26100.0 mfapi.h / mftransform.h).
constexpr CLSID kClsidAacRemuxer = {0xBBA922ED, 0x0AB7, 0x40A7, {0x9E, 0x69, 0x49, 0x59, 0x84, 0x86, 0x6A, 0x23}};
constexpr CLSID kClsidAacDecoder = {0x8C6D1E2A, 0x4F3B, 0x4A79, {0x9E, 0x51, 0x2D, 0x7A, 0x0C, 0x8B, 0x6E, 0x41}};
constexpr IID kIidUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr IID kIidClassFactory = {0x00000001, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr IID kIidMFTransform = {0xBF94C121, 0x5B05, 0x4E6F, {0x80, 0x00, 0xBA, 0x59, 0x89, 0x61, 0x41, 0x4D}};

constexpr GUID kMajorAudio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kSubtypeAac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kSubtypeAdts = {0x00001600, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
constexpr GUID kSubtypeRawAac1 = {0x000000FF, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

constexpr GUID kMtMajorType = {0x48EBA18E, 0xF8C9, 0x4687, {0xBF, 0x11, 0x0A, 0x74, 0xC9, 0xF9, 0x6A, 0x8F}};
constexpr GUID kMtSubtype = {0xF7E34C9A, 0x42E8, 0x4714, {0xB7, 0x4B, 0xCB, 0x29, 0xD7, 0x2C, 0x35, 0xE5}};
constexpr GUID kMtAllSamplesIndependent = {0xC9173739, 0x5E56, 0x461C, {0xB7, 0x13, 0x46, 0xFB, 0x99, 0x5C, 0xB9, 0x5F}};
constexpr GUID kMtFixedSizeSamples = {0xB8EBEAF7, 0x6333, 0x41B9, {0xA4, 0x5C, 0x1F, 0x05, 0x93, 0x36, 0x8D, 0xB8}};
constexpr GUID kMtSampleSize = {0xDAD3AB78, 0x1990, 0x408B, {0xBC, 0xE2, 0xEB, 0xA6, 0x73, 0xDA, 0xCC, 0x10}};
constexpr GUID kMtAudioNumChannels = {0x37E48BF5, 0x645E, 0x4C5B, {0x89, 0xDE, 0xAD, 0xA9, 0xE2, 0x9B, 0x69, 0x6A}};
constexpr GUID kMtAudioSamplesPerSecond = {0x5FAEEAE7, 0x0290, 0x4C31, {0x9E, 0x8A, 0xC5, 0x34, 0xF6, 0x8D, 0x9D, 0xBA}};
constexpr GUID kMtAudioAvgBytesPerSecond = {0x1AAB75C8, 0xCFEF, 0x451C, {0xAB, 0x95, 0xAC, 0x03, 0x4B, 0x8E, 0x17, 0x31}};
constexpr GUID kMtAudioBlockAlignment = {0x322DE230, 0x9EEB, 0x43BD, {0xAB, 0x7A, 0xFF, 0x41, 0x22, 0x51, 0x54, 0x1D}};
constexpr GUID kMtAudioBitsPerSample = {0xF2DEB57F, 0x40FA, 0x4764, {0xAA, 0x33, 0xED, 0x4F, 0x2D, 0x1F, 0xF6, 0x69}};
constexpr GUID kMtAudioChannelMask = {0x55FB5765, 0x644A, 0x4CAF, {0x84, 0x79, 0x93, 0x89, 0x83, 0xBB, 0x15, 0x88}};
constexpr GUID kMtUserData = {0xB6BC765F, 0x4C3B, 0x40A4, {0xBD, 0x51, 0x25, 0x35, 0xB6, 0x6F, 0xE0, 0x9D}};
constexpr GUID kMtAacPayloadType = {0xBFBABE79, 0x7434, 0x4D1C, {0x94, 0xF0, 0x72, 0xA3, 0xB9, 0xE1, 0x71, 0x88}};
constexpr GUID kMtAacProfileLevel = {0x7632F0E6, 0x9538, 0x4D61, {0xAC, 0xDA, 0xEA, 0x29, 0xC8, 0xC1, 0x44, 0x56}};
constexpr GUID kSampleDiscontinuity = {0x9CDF01D9, 0xA0F0, 0x43BA, {0xB0, 0x77, 0xEA, 0xA0, 0x6C, 0xBD, 0x72, 0x8A}};

bool same_guid(REFGUID a, REFGUID b) { return memcmp(&a, &b, sizeof(GUID)) == 0; }

// Computes (frames * 10,000,000) / rate using 32-bit division so ARM32 needs no __rt_udiv64 helper.
LONGLONG frames_to_hns(uint32_t frames, uint32_t rate) {
    if (!rate) rate = 48000u;
    const uint32_t num = frames * 10000u;  // safe up to 429,496 frames (~9 s at 48 kHz)
    const uint32_t q = num / rate;
    const uint32_t r = num % rate;
    return static_cast<LONGLONG>(q) * 1000LL + static_cast<LONGLONG>((r * 1000u) / rate);
}

uint32_t default_channel_mask(uint32_t ch) {
    switch (ch) {
        case 1: return 0x4;    // SPEAKER_FRONT_CENTER
        case 2: return 0x3;    // SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT
        case 3: return 0x7;    // and the centre
        case 4: return 0x107;  // and one at the back
        case 5: return 0x37;   // and two at the back
        case 6: return 0x3F;   // 5.1
        case 7: return 0x13F;  // 6.1
        case 8: return 0x63F;  // 7.1
        default: return ch >= 2 ? 0x3 : 0x4;
    }
}

struct MfPlat {
    using CreateMediaTypeFn = HRESULT(WINAPI*)(IMFMediaType**);
    using CreateSampleFn = HRESULT(WINAPI*)(IMFSample**);
    using CreateMemoryBufferFn = HRESULT(WINAPI*)(DWORD, IMFMediaBuffer**);
    using CreateAttributesFn = HRESULT(WINAPI*)(IMFAttributes**, UINT32);

    volatile LONG ready = 0;
    CreateMediaTypeFn create_media_type = nullptr;
    CreateSampleFn create_sample = nullptr;
    CreateMemoryBufferFn create_memory_buffer = nullptr;
    CreateAttributesFn create_attributes = nullptr;

    // Several threads may get here at once. None waits for another: each finds the same functions and stores the same
    // addresses, and `ready` is set after them. mfplat.dll stays loaded.
    bool init() {
        if (InterlockedCompareExchange(&ready, 0, 0)) return true;
        HMODULE m = LoadLibraryW(L"mfplat.dll");
        if (!m) return false;
        auto cmt = reinterpret_cast<CreateMediaTypeFn>(GetProcAddress(m, "MFCreateMediaType"));
        auto cs = reinterpret_cast<CreateSampleFn>(GetProcAddress(m, "MFCreateSample"));
        auto cmb = reinterpret_cast<CreateMemoryBufferFn>(GetProcAddress(m, "MFCreateMemoryBuffer"));
        auto ca = reinterpret_cast<CreateAttributesFn>(GetProcAddress(m, "MFCreateAttributes"));
        if (!cmt || !cs || !cmb || !ca) return false;
        create_media_type = cmt;
        create_sample = cs;
        create_memory_buffer = cmb;
        create_attributes = ca;
        InterlockedExchange(&ready, 1);
        return true;
    }
};

MfPlat g_mf;

// Bytes waiting for the rest of their frame. What is taken from the front only moves `at`; the bytes themselves move once,
// at the next append, so that a buffer full of tiny frames does not cost the square of its length.
struct ByteBuf {
    uint8_t* data = nullptr;
    size_t at = 0;
    size_t len = 0;
    size_t cap = 0;

    ~ByteBuf() { free_buf(); }
    void free_buf() {
        if (data) HeapFree(GetProcessHeap(), 0, data);
        data = nullptr;
        at = len = cap = 0;
    }
    void clear() { at = len = 0; }
    uint8_t* front() const { return data + at; }
    size_t size() const { return len - at; }
    bool append(const uint8_t* src, size_t n) {
        if (!n) return true;
        if (at) {
            memmove(data, data + at, len - at);
            len -= at;
            at = 0;
        }
        if (n > SIZE_MAX / 4 - len) return false;
        if (len + n > cap) {
            size_t ncap = cap ? cap : 4096;
            while (ncap < len + n) ncap *= 2;
            uint8_t* p = static_cast<uint8_t*>(
                data ? HeapReAlloc(GetProcessHeap(), 0, data, ncap) : HeapAlloc(GetProcessHeap(), 0, ncap));
            if (!p) return false;
            data = p;
            cap = ncap;
        }
        memcpy(data + len, src, n);
        len += n;
        return true;
    }
    void consume(size_t n) {
        at += n;
        if (at >= len) at = len = 0;
    }
};

struct QueuedFrame {
    uint8_t* data = nullptr;
    uint32_t len = 0;
    LONGLONG time = 0;
    LONGLONG duration = 0;
    bool has_time = false;
    bool discontinuity = false;
};

struct FrameQueue {
    static constexpr size_t kCap = 256;
    QueuedFrame items[kCap]{};
    size_t head = 0;
    size_t count = 0;

    ~FrameQueue() { clear(); }

    void clear() {
        for (size_t i = 0; i < count; ++i) {
            QueuedFrame& q = items[(head + i) % kCap];
            if (q.data) HeapFree(GetProcessHeap(), 0, q.data);
            q = {};
        }
        head = count = 0;
    }

    bool push(const uint8_t* bytes, uint32_t len, LONGLONG time, LONGLONG dur, bool has_time, bool disc) {
        if (full()) return false;
        uint8_t* copy = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0, len ? len : 1));
        if (!copy) return false;
        if (len) memcpy(copy, bytes, len);
        items[(head + count) % kCap] = {copy, len, time, dur, has_time, disc};
        ++count;
        return true;
    }

    bool full() const { return count >= kCap; }

    bool peek(QueuedFrame& out) const {
        if (!count) return false;
        out = items[head];
        return true;
    }

    bool pop(QueuedFrame& out) {
        if (!count) return false;
        out = items[head];
        items[head] = {};
        head = (head + 1) % kCap;
        --count;
        return true;
    }
};

struct ScopedLock {
    CRITICAL_SECTION* cs;
    explicit ScopedLock(CRITICAL_SECTION* c) : cs(c) { EnterCriticalSection(cs); }
    ~ScopedLock() { LeaveCriticalSection(cs); }
};

// Shared helper to deliver one QueuedFrame into an MFT_OUTPUT_DATA_BUFFER.
// Does NOT free f.data so the caller keeps the frame queued on failure and frees it only after popping on S_OK.
HRESULT deliver_output_sample(const QueuedFrame& f, bool more_pending, MFT_OUTPUT_DATA_BUFFER* out_buf) {
    IMFSample* out_sample = out_buf->pSample;
    bool allocated_sample = false;
    if (!out_sample) {
        HRESULT hr = g_mf.create_sample(&out_sample);
        if (FAILED(hr) || !out_sample) return FAILED(hr) ? hr : E_OUTOFMEMORY;
        allocated_sample = true;
    }

    IMFMediaBuffer* buf = nullptr;
    if (!allocated_sample) {
        DWORD buf_count = 0;
        if (SUCCEEDED(out_sample->GetBufferCount(&buf_count)) && buf_count > 0) {
            if (SUCCEEDED(out_sample->GetBufferByIndex(0, &buf)) && buf) {
                DWORD max_len = 0;
                if (FAILED(buf->GetMaxLength(&max_len)) || max_len < f.len) {
                    buf->Release();
                    buf = nullptr;
                    out_sample->RemoveAllBuffers();
                }
            }
        }
    }
    bool added_buf = false;
    if (!buf) {
        HRESULT hr = g_mf.create_memory_buffer(f.len ? f.len : 1, &buf);
        if (FAILED(hr) || !buf) {
            if (allocated_sample) out_sample->Release();
            return FAILED(hr) ? hr : E_OUTOFMEMORY;
        }
        added_buf = true;
    }

    BYTE* dst = nullptr;
    HRESULT hr = buf->Lock(&dst, nullptr, nullptr);
    if (FAILED(hr) || !dst) {
        if (SUCCEEDED(hr)) {
            buf->Unlock();
            hr = E_POINTER;
        }
        buf->Release();
        if (allocated_sample) out_sample->Release();
        return hr;
    }
    if (f.len) memcpy(dst, f.data, f.len);
    buf->Unlock();
    hr = buf->SetCurrentLength(f.len);
    if (SUCCEEDED(hr) && added_buf) hr = out_sample->AddBuffer(buf);
    buf->Release();
    if (FAILED(hr)) {
        if (allocated_sample) out_sample->Release();
        return hr;
    }

    if (f.has_time) out_sample->SetSampleTime(f.time);
    if (f.duration > 0) out_sample->SetSampleDuration(f.duration);
    if (f.discontinuity) out_sample->SetUINT32(kSampleDiscontinuity, 1);

    out_buf->pSample = out_sample;
    out_buf->pEvents = nullptr;
    out_buf->dwStatus = more_pending ? MFT_OUTPUT_DATA_BUFFER_INCOMPLETE : 0;
    return S_OK;
}

// Parses common AAC input media type fields (used by both ReMuxer and Decoder).
struct AacInputDesc {
    uint32_t sample_rate = 48000;
    uint32_t channels = 2;
    uint32_t bits_per_sample = 16;
    uint32_t avg_bytes_per_sec = 0;
    uint32_t profile_level = 0x29;
    uint32_t payload_type = 0;
    bool has_payload = false;
    uint8_t aot = 2;
    uint8_t asc[16]{0x11, 0x90};
    size_t asc_len = 2;
};

HRESULT parse_aac_input_type(IMFMediaType* mt, AacInputDesc& d) {
    GUID major{}, sub{};
    if (FAILED(mt->GetGUID(kMtMajorType, &major)) || !same_guid(major, kMajorAudio)) return MF_E_INVALIDMEDIATYPE;
    if (FAILED(mt->GetGUID(kMtSubtype, &sub)) ||
        (!same_guid(sub, kSubtypeAac) && !same_guid(sub, kSubtypeAdts) && !same_guid(sub, kSubtypeRawAac1)))
        return MF_E_INVALIDMEDIATYPE;

    d = {};
    mt->GetUINT32(kMtAudioSamplesPerSecond, &d.sample_rate);
    mt->GetUINT32(kMtAudioNumChannels, &d.channels);
    mt->GetUINT32(kMtAudioBitsPerSample, &d.bits_per_sample);
    mt->GetUINT32(kMtAudioAvgBytesPerSecond, &d.avg_bytes_per_sec);
    mt->GetUINT32(kMtAacProfileLevel, &d.profile_level);
    if (d.sample_rate == 0 || d.channels == 0 || d.channels > 8) return MF_E_INVALIDMEDIATYPE;
    if (!d.bits_per_sample) d.bits_per_sample = 16;

    d.has_payload = SUCCEEDED(mt->GetUINT32(kMtAacPayloadType, &d.payload_type));
    if (!same_guid(sub, kSubtypeAac)) {
        d.payload_type = same_guid(sub, kSubtypeAdts) ? 1 : 0;
        d.has_payload = true;
    }

    uint8_t asc[16]{};
    size_t asc_len = 0;
    uint8_t ud[64]{};
    UINT32 ud_len = 0;
    if (SUCCEEDED(mt->GetBlob(kMtUserData, ud, sizeof ud, &ud_len)) && ud_len >= 2) {
        if (ud_len >= 12 && same_guid(sub, kSubtypeAac)) {
            if (!d.has_payload) {
                d.payload_type = static_cast<uint32_t>(ud[0] | (ud[1] << 8));
                d.has_payload = true;
            }
            const uint16_t pl = static_cast<uint16_t>(ud[2] | (ud[3] << 8));
            if (pl) d.profile_level = pl;
            if (ud_len > 12) {
                asc_len = (ud_len - 12 <= sizeof asc) ? (ud_len - 12) : sizeof asc;
                memcpy(asc, ud + 12, asc_len);
            }
        } else {
            asc_len = (ud_len <= sizeof asc) ? ud_len : sizeof asc;
            memcpy(asc, ud, asc_len);
        }
    }
    if (d.payload_type > 1) return MF_E_INVALIDMEDIATYPE;

    if (asc_len >= 2) {
        memcpy(d.asc, asc, asc_len);
        d.asc_len = asc_len;
        uint8_t aot = 2;
        uint32_t r2 = 0, c2 = 0;
        if (pntaac::parse_audio_specific_config(d.asc, d.asc_len, aot, r2, c2)) d.aot = aot;
    } else {
        d.aot = 2;
        pntaac::make_audio_specific_config(d.aot, d.sample_rate, d.channels, d.asc);
        d.asc_len = 2;
    }
    return S_OK;
}

// ============================================================================================
// 1. AAC Audio ReMuxer MFT ({BBA922ED-0AB7-40A7-9E69-495984866A23})
// ============================================================================================
class AacRemuxerMft final : public IMFTransform {
public:
    AacRemuxerMft() {
        InterlockedIncrement(&g_objects);
        InitializeCriticalSection(&cs_);
        if (g_mf.init()) g_mf.create_attributes(&attrs_, 4);
    }
    ~AacRemuxerMft() {
        if (in_type_) in_type_->Release();
        if (out_type_) out_type_->Release();
        if (attrs_) attrs_->Release();
        queue_.clear();
        pending_.free_buf();
        DeleteCriticalSection(&cs_);
        InterlockedDecrement(&g_objects);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (same_guid(riid, kIidUnknown) || same_guid(riid, kIidMFTransform)) {
            *ppv = static_cast<IMFTransform*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    HRESULT STDMETHODCALLTYPE GetStreamLimits(DWORD* a, DWORD* b, DWORD* c, DWORD* d) override {
        if (!a || !b || !c || !d) return E_POINTER;
        *a = *b = *c = *d = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamCount(DWORD* a, DWORD* b) override {
        if (!a || !b) return E_POINTER;
        *a = *b = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetInputStreamInfo(DWORD id, MFT_INPUT_STREAM_INFO* info) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        info->hnsMaxLatency = 0;
        info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER;
        info->cbSize = 0;
        info->cbMaxLookahead = 0;
        info->cbAlignment = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamInfo(DWORD id, MFT_OUTPUT_STREAM_INFO* info) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        info->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER |
                        MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES;
        info->cbSize = 8192;
        info->cbAlignment = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(IMFAttributes** out) override {
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!attrs_) return E_NOTIMPL;
        *out = attrs_;
        attrs_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetOutputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetInputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        *out = nullptr;
        if (index >= 2) return MF_E_NO_MORE_TYPES;
        if (!g_mf.init()) return E_FAIL;
        IMFMediaType* mt = nullptr;
        HRESULT hr = g_mf.create_media_type(&mt);
        if (FAILED(hr)) return hr;
        mt->SetGUID(kMtMajorType, kMajorAudio);
        mt->SetGUID(kMtSubtype, index == 0 ? kSubtypeAac : kSubtypeRawAac1);
        *out = mt;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        *out = nullptr;
        ScopedLock lk(&cs_);
        if (!in_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (index >= 2) return MF_E_NO_MORE_TYPES;
        if (!g_mf.init()) return E_FAIL;
        return make_output_type(index == 0 ? 0u : 1u, out);
    }

    HRESULT STDMETHODCALLTYPE SetInputType(DWORD id, IMFMediaType* mt, DWORD flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        ScopedLock lk(&cs_);
        if (!mt) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) {
                if (in_type_) in_type_->Release(), in_type_ = nullptr;
                if (out_type_) out_type_->Release(), out_type_ = nullptr;
                reset_state_locked();
            }
            return S_OK;
        }
        AacInputDesc d{};
        HRESULT hr = parse_aac_input_type(mt, d);
        if (FAILED(hr)) return hr;
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

        // Another format: the output type agreed on for the old one does not hold any longer.
        if (out_type_ && (d.sample_rate != in_desc_.sample_rate || d.channels != in_desc_.channels))
            out_type_->Release(), out_type_ = nullptr;
        if (in_type_) in_type_->Release();
        in_type_ = mt;
        in_type_->AddRef();
        in_desc_ = d;
        in_payload_type_ = d.has_payload ? d.payload_type : 1u;
        in_payload_auto_ = !d.has_payload;
        reset_state_locked();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetOutputType(DWORD id, IMFMediaType* mt, DWORD flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        ScopedLock lk(&cs_);
        if (!in_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (!mt) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) {
                if (out_type_) out_type_->Release(), out_type_ = nullptr;
                reset_state_locked();
            }
            return S_OK;
        }
        GUID major{}, sub{};
        if (FAILED(mt->GetGUID(kMtMajorType, &major)) || !same_guid(major, kMajorAudio)) return MF_E_INVALIDMEDIATYPE;
        if (FAILED(mt->GetGUID(kMtSubtype, &sub)) || (!same_guid(sub, kSubtypeAac) && !same_guid(sub, kSubtypeRawAac1)))
            return MF_E_INVALIDMEDIATYPE;
        uint32_t rate = in_desc_.sample_rate, ch = in_desc_.channels;
        mt->GetUINT32(kMtAudioSamplesPerSecond, &rate);
        mt->GetUINT32(kMtAudioNumChannels, &ch);
        if (rate != in_desc_.sample_rate || ch != in_desc_.channels) return MF_E_INVALIDMEDIATYPE;

        uint32_t payload = 0;
        if (!same_guid(sub, kSubtypeRawAac1) && FAILED(mt->GetUINT32(kMtAacPayloadType, &payload))) {
            uint8_t ud[64]{};
            UINT32 ud_len = 0;
            if (SUCCEEDED(mt->GetBlob(kMtUserData, ud, sizeof ud, &ud_len)) && ud_len >= 12)
                payload = static_cast<uint32_t>(ud[0] | (ud[1] << 8));
        }
        if (payload > 1) return MF_E_INVALIDMEDIATYPE;
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

        if (out_type_) out_type_->Release();
        out_type_ = mt;
        out_type_->AddRef();
        out_payload_type_ = payload;
        reset_state_locked();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetInputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_) return *out = nullptr, MF_E_TRANSFORM_TYPE_NOT_SET;
        *out = in_type_;
        in_type_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!out_type_) return *out = nullptr, MF_E_TRANSFORM_TYPE_NOT_SET;
        *out = out_type_;
        out_type_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStatus(DWORD id, DWORD* flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!flags) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        *flags = queue_.count == 0 ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStatus(DWORD* flags) override {
        if (!flags) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        *flags = queue_.count > 0 ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessMessage(MFT_MESSAGE_TYPE msg, ULONG_PTR) override {
        ScopedLock lk(&cs_);
        if (msg == MFT_MESSAGE_COMMAND_FLUSH) reset_state_locked();
        if (msg == MFT_MESSAGE_COMMAND_DRAIN && !more_) pending_.clear();  // the rest of that frame does not come
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ProcessInput(DWORD id, IMFSample* sample, DWORD) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!sample) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (queue_.count > 0) return MF_E_NOTACCEPTING;

        IMFMediaBuffer* buf = nullptr;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr) || !buf) return FAILED(hr) ? hr : E_FAIL;

        BYTE* ptr = nullptr;
        DWORD cur_len = 0, max_len = 0;
        hr = buf->Lock(&ptr, &max_len, &cur_len);
        if (FAILED(hr)) {
            buf->Release();
            return hr;
        }

        LONGLONG st = 0, dur = 0;
        const bool has_st = SUCCEEDED(sample->GetSampleTime(&st));
        const bool has_dur = SUCCEEDED(sample->GetSampleDuration(&dur));
        UINT32 disc_val = 0;
        const bool disc = SUCCEEDED(sample->GetUINT32(kSampleDiscontinuity, &disc_val)) && disc_val != 0;

        if (in_payload_auto_ && cur_len >= 2) {
            in_payload_type_ = (ptr[0] == 0xFF && (ptr[1] & 0xF6) == 0xF0) ? 1u : 0u;
            in_payload_auto_ = false;
        }

        const LONGLONG frame_dur = frames_to_hns(1024u, in_desc_.sample_rate);
        if (disc) pending_.clear();
        if (has_st && (!has_next_time_ || pending_.size() == 0)) {
            next_time_ = st;
            has_next_time_ = true;
        }

        HRESULT result = S_OK;
        if (in_payload_type_ == 1) {
            disc_ = disc_ || disc;
            result = pending_.append(ptr, cur_len) ? split_pending_locked() : E_OUTOFMEMORY;
        } else if (cur_len > 0) {
            const LONGLONG fd = has_dur && dur > 0 ? dur : frame_dur;
            if (out_payload_type_ == 0) {
                if (!queue_.push(ptr, cur_len, has_st ? st : next_time_, fd, has_st || has_next_time_, disc))
                    result = E_OUTOFMEMORY;
            } else {
                uint8_t hdr[7];
                const uint8_t fi = pntaac::sample_rate_index(in_desc_.sample_rate);
                const uint8_t ch_cfg = pntaac::channel_config_from_count(in_desc_.channels);
                if (!pntaac::write_adts_header(hdr, in_desc_.aot, fi, ch_cfg, cur_len)) {
                    result = E_INVALIDARG;
                } else {
                    ByteBuf tmp;
                    if (!tmp.append(hdr, 7) || !tmp.append(ptr, cur_len) ||
                        !queue_.push(tmp.data, static_cast<uint32_t>(tmp.len), has_st ? st : next_time_, fd,
                                     has_st || has_next_time_, disc))
                        result = E_OUTOFMEMORY;
                }
            }
            if (has_next_time_) next_time_ += fd;
        }

        buf->Unlock();
        buf->Release();
        return result;
    }

    HRESULT STDMETHODCALLTYPE ProcessOutput(DWORD, DWORD count, MFT_OUTPUT_DATA_BUFFER* samples, DWORD* status) override {
        if (status) *status = 0;
        if (!samples || count < 1) return E_INVALIDARG;
        if (samples[0].dwStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;

        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (queue_.count == 0) return MF_E_TRANSFORM_NEED_MORE_INPUT;
        if (!g_mf.init()) return E_FAIL;

        QueuedFrame f{};
        queue_.peek(f);
        HRESULT hr = deliver_output_sample(f, queue_.count > 1 || more_, &samples[0]);
        if (SUCCEEDED(hr)) {
            queue_.pop(f);
            if (f.data) HeapFree(GetProcessHeap(), 0, f.data);
            if (more_ && queue_.count == 0) split_pending_locked();
        }
        return hr;
    }

private:
    // Queues the whole frames in pending_. When the queue is full the rest stays there (more_), until it is empty again.
    HRESULT split_pending_locked() {
        more_ = false;
        for (;;) {
            if (queue_.full()) return more_ = true, S_OK;
            pntaac::AdtsFrame f{};
            const auto status = pntaac::parse_adts_frame(pending_.front(), pending_.size(), f);
            if (status != pntaac::AdtsStatus::Ok) {
                pending_.consume(status == pntaac::AdtsStatus::NoSync ? pending_.size() : f.offset);
                return S_OK;
            }
            const LONGLONG fd = frames_to_hns(1024u * f.num_raw_blocks, pntaac::sample_rate_from_index(f.freq_index));
            const bool raw = out_payload_type_ == 0;
            const uint8_t* bytes = pending_.front() + f.offset + (raw ? f.header_len : 0);
            const uint32_t len = static_cast<uint32_t>(raw ? f.payload_len : f.frame_len);
            HRESULT hr = S_OK;
            if (raw && f.num_raw_blocks > 1) {
                // Several blocks have no borders that could be found without decoding them: not one raw access unit.
                if (skipped_++ < 3) say("[pntaac-remux] skipping ADTS frame with %u raw data blocks", f.num_raw_blocks);
            } else if (len > 0) {
                if (queue_.push(bytes, len, next_time_, fd, has_next_time_, disc_)) disc_ = false;
                else hr = E_OUTOFMEMORY;
            }
            if (has_next_time_) next_time_ += fd;
            pending_.consume(f.offset + f.frame_len);
            if (FAILED(hr)) return hr;
        }
    }

    HRESULT make_output_type(uint32_t payload, IMFMediaType** out) {
        IMFMediaType* mt = nullptr;
        HRESULT hr = g_mf.create_media_type(&mt);
        if (FAILED(hr)) return hr;
        mt->SetGUID(kMtMajorType, kMajorAudio);
        mt->SetGUID(kMtSubtype, kSubtypeAac);
        mt->SetUINT32(kMtAllSamplesIndependent, 1);
        mt->SetUINT32(kMtAudioSamplesPerSecond, in_desc_.sample_rate);
        mt->SetUINT32(kMtAudioNumChannels, in_desc_.channels);
        mt->SetUINT32(kMtAudioBitsPerSample, in_desc_.bits_per_sample);
        mt->SetUINT32(kMtAudioBlockAlignment, 1);
        if (in_desc_.avg_bytes_per_sec) mt->SetUINT32(kMtAudioAvgBytesPerSecond, in_desc_.avg_bytes_per_sec);
        mt->SetUINT32(kMtAacPayloadType, payload);
        mt->SetUINT32(kMtAacProfileLevel, in_desc_.profile_level);
        uint8_t ud[32]{};
        const size_t ud_len = pntaac::build_heaac_user_data(
            static_cast<uint16_t>(payload), static_cast<uint16_t>(in_desc_.profile_level), in_desc_.asc, in_desc_.asc_len,
            ud, sizeof ud);
        if (ud_len) mt->SetBlob(kMtUserData, ud, static_cast<UINT32>(ud_len));
        *out = mt;
        return S_OK;
    }

    void reset_state_locked() {
        queue_.clear();
        pending_.clear();
        next_time_ = 0;
        has_next_time_ = false;
        more_ = disc_ = false;
        skipped_ = 0;
    }

    volatile LONG ref_ = 1;
    CRITICAL_SECTION cs_{};
    IMFAttributes* attrs_ = nullptr;
    IMFMediaType* in_type_ = nullptr;
    IMFMediaType* out_type_ = nullptr;
    AacInputDesc in_desc_{};
    uint32_t in_payload_type_ = 1;
    uint32_t out_payload_type_ = 0;
    bool in_payload_auto_ = true;
    ByteBuf pending_;
    FrameQueue queue_;
    LONGLONG next_time_ = 0;
    bool has_next_time_ = false;
    bool more_ = false;  // the queue was full: pending_ still has whole frames
    bool disc_ = false;  // the next frame is the first after a gap
    int skipped_ = 0;
};

// ============================================================================================
// 2. AAC Audio Decoder MFT ({8C6D1E2A-4F3B-4A79-9E51-2D7A0C8B6E41}) powered by FAAD2
// ============================================================================================
class AacDecoderMft final : public IMFTransform {
public:
    AacDecoderMft() {
        InterlockedIncrement(&g_objects);
        InitializeCriticalSection(&cs_);
        if (g_mf.init()) g_mf.create_attributes(&attrs_, 4);
    }
    ~AacDecoderMft() {
        close_decoder_locked();
        if (in_type_) in_type_->Release();
        if (out_type_) out_type_->Release();
        if (attrs_) attrs_->Release();
        queue_.clear();
        pending_.free_buf();
        DeleteCriticalSection(&cs_);
        InterlockedDecrement(&g_objects);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (same_guid(riid, kIidUnknown) || same_guid(riid, kIidMFTransform)) {
            *ppv = static_cast<IMFTransform*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&ref_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    HRESULT STDMETHODCALLTYPE GetStreamLimits(DWORD* a, DWORD* b, DWORD* c, DWORD* d) override {
        if (!a || !b || !c || !d) return E_POINTER;
        *a = *b = *c = *d = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamCount(DWORD* a, DWORD* b) override {
        if (!a || !b) return E_POINTER;
        *a = *b = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetInputStreamInfo(DWORD id, MFT_INPUT_STREAM_INFO* info) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        info->hnsMaxLatency = 0;
        info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER;
        info->cbSize = 0;
        info->cbMaxLookahead = 0;
        info->cbAlignment = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamInfo(DWORD id, MFT_OUTPUT_STREAM_INFO* info) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        const uint32_t sample_bytes = out_float_ ? 4u : 2u;
        info->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER |
                        MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES;
        info->cbSize = 2048u * out_channels_ * sample_bytes;
        info->cbAlignment = 4;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(IMFAttributes** out) override {
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!attrs_) return E_NOTIMPL;
        *out = attrs_;
        attrs_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetOutputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetInputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        *out = nullptr;
        if (index >= 3) return MF_E_NO_MORE_TYPES;
        if (!g_mf.init()) return E_FAIL;
        IMFMediaType* mt = nullptr;
        HRESULT hr = g_mf.create_media_type(&mt);
        if (FAILED(hr)) return hr;
        mt->SetGUID(kMtMajorType, kMajorAudio);
        mt->SetGUID(kMtSubtype, index == 0 ? kSubtypeAac : index == 1 ? kSubtypeRawAac1 : kSubtypeAdts);
        *out = mt;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetOutputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        *out = nullptr;
        ScopedLock lk(&cs_);
        if (!in_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (index >= 2) return MF_E_NO_MORE_TYPES;
        if (!g_mf.init()) return E_FAIL;
        // Offer IEEE Float (32-bit) first (preferred by MF audio pipeline), then 16-bit PCM.
        return make_pcm_type(index == 0, out);
    }

    HRESULT STDMETHODCALLTYPE SetInputType(DWORD id, IMFMediaType* mt, DWORD flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        ScopedLock lk(&cs_);
        if (!mt) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) {
                close_decoder_locked();
                if (in_type_) in_type_->Release(), in_type_ = nullptr;
                if (out_type_) out_type_->Release(), out_type_ = nullptr;
                reset_state_locked();
            }
            return S_OK;
        }
        AacInputDesc d{};
        HRESULT hr = parse_aac_input_type(mt, d);
        if (FAILED(hr)) return hr;
        uint32_t rate = 0, ch = 0;
        if (flags & MFT_SET_TYPE_TEST_ONLY) {
            NeAACDecHandle dec = open_decoder(d.asc, d.asc_len, rate, ch);
            if (!dec) return MF_E_INVALIDMEDIATYPE;
            NeAACDecClose(dec);
            return S_OK;
        }
        // A type that is refused changes nothing: the one from before goes on.
        if (!init_decoder_locked(d.asc, d.asc_len, rate, ch)) return MF_E_INVALIDMEDIATYPE;
        if (in_type_) in_type_->Release();
        in_type_ = mt;
        in_type_->AddRef();
        in_desc_ = d;
        in_payload_type_ = d.has_payload ? d.payload_type : 0u;
        in_payload_auto_ = !d.has_payload;
        // Another format: the output type agreed on for the old one does not hold any longer.
        if (out_type_ && (rate != out_rate_ || ch != out_channels_)) out_type_->Release(), out_type_ = nullptr;
        out_rate_ = rate;
        out_channels_ = ch;
        reset_state_locked();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetOutputType(DWORD id, IMFMediaType* mt, DWORD flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        ScopedLock lk(&cs_);
        if (!in_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (!mt) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) {
                if (out_type_) out_type_->Release(), out_type_ = nullptr;
                reset_state_locked();
            }
            return S_OK;
        }
        GUID major{}, sub{};
        if (FAILED(mt->GetGUID(kMtMajorType, &major)) || !same_guid(major, kMajorAudio)) return MF_E_INVALIDMEDIATYPE;
        if (FAILED(mt->GetGUID(kMtSubtype, &sub))) return MF_E_INVALIDMEDIATYPE;

        const bool is_float = same_guid(sub, kSubtypeFloat);
        const bool is_pcm = same_guid(sub, kSubtypePcm);
        if (!is_float && !is_pcm) return MF_E_INVALIDMEDIATYPE;

        uint32_t rate = out_rate_, ch = out_channels_, bits = is_float ? 32u : 16u;
        mt->GetUINT32(kMtAudioSamplesPerSecond, &rate);
        mt->GetUINT32(kMtAudioNumChannels, &ch);
        mt->GetUINT32(kMtAudioBitsPerSample, &bits);
        if (rate != out_rate_ || ch != out_channels_) return MF_E_INVALIDMEDIATYPE;
        if (is_float && bits != 32u) return MF_E_INVALIDMEDIATYPE;
        if (is_pcm && bits != 16u) return MF_E_INVALIDMEDIATYPE;
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

        if (out_type_) out_type_->Release();
        out_type_ = mt;
        out_type_->AddRef();
        out_float_ = is_float;
        reset_state_locked();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetInputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_) return *out = nullptr, MF_E_TRANSFORM_TYPE_NOT_SET;
        *out = in_type_;
        in_type_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!out) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!out_type_) return *out = nullptr, MF_E_TRANSFORM_TYPE_NOT_SET;
        *out = out_type_;
        out_type_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStatus(DWORD id, DWORD* flags) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!flags) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        *flags = queue_.count == 0 ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStatus(DWORD* flags) override {
        if (!flags) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        *flags = queue_.count > 0 ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE ProcessMessage(MFT_MESSAGE_TYPE msg, ULONG_PTR) override {
        ScopedLock lk(&cs_);
        if (msg == MFT_MESSAGE_COMMAND_FLUSH) {
            reset_state_locked();
            if (dec_) NeAACDecPostSeekReset(dec_, 0);
        }
        if (msg == MFT_MESSAGE_COMMAND_DRAIN && !more_) pending_.clear();  // the rest of that frame does not come
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ProcessInput(DWORD id, IMFSample* sample, DWORD) override {
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        if (!sample) return E_POINTER;
        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_ || !dec_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (queue_.count > 0) return MF_E_NOTACCEPTING;

        IMFMediaBuffer* buf = nullptr;
        HRESULT hr = sample->ConvertToContiguousBuffer(&buf);
        if (FAILED(hr) || !buf) return FAILED(hr) ? hr : E_FAIL;

        BYTE* ptr = nullptr;
        DWORD cur_len = 0, max_len = 0;
        hr = buf->Lock(&ptr, &max_len, &cur_len);
        if (FAILED(hr)) {
            buf->Release();
            return hr;
        }

        LONGLONG st = 0;
        const bool has_st = SUCCEEDED(sample->GetSampleTime(&st));
        UINT32 disc_val = 0;
        const bool disc = SUCCEEDED(sample->GetUINT32(kSampleDiscontinuity, &disc_val)) && disc_val != 0;

        if (in_payload_auto_ && cur_len >= 2) {
            in_payload_type_ = (ptr[0] == 0xFF && (ptr[1] & 0xF6) == 0xF0) ? 1u : 0u;
            in_payload_auto_ = false;
        }

        if (disc) pending_.clear();
        if (has_st && (!has_next_time_ || pending_.size() == 0)) {
            next_time_ = st;
            has_next_time_ = true;
        }
        if (disc) NeAACDecPostSeekReset(dec_, 0);

        HRESULT result = S_OK;
        disc_ = disc_ || disc;
        if (in_payload_type_ == 1) {
            result = pending_.append(ptr, cur_len) ? decode_pending_locked() : E_OUTOFMEMORY;
        } else if (cur_len > 0) {
            if (!decode_raw_au_locked(ptr, cur_len)) result = E_OUTOFMEMORY;
        }

        buf->Unlock();
        buf->Release();
        return result;
    }

    HRESULT STDMETHODCALLTYPE ProcessOutput(DWORD, DWORD count, MFT_OUTPUT_DATA_BUFFER* samples, DWORD* status) override {
        if (status) *status = 0;
        if (!samples || count < 1) return E_INVALIDARG;
        if (samples[0].dwStreamID != 0) return MF_E_INVALIDSTREAMNUMBER;

        ScopedLock lk(&cs_);
        if (!in_type_ || !out_type_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (queue_.count == 0) return MF_E_TRANSFORM_NEED_MORE_INPUT;
        if (!g_mf.init()) return E_FAIL;

        QueuedFrame f{};
        queue_.peek(f);
        HRESULT hr = deliver_output_sample(f, queue_.count > 1 || more_, &samples[0]);
        if (SUCCEEDED(hr)) {
            queue_.pop(f);
            if (f.data) HeapFree(GetProcessHeap(), 0, f.data);
            if (more_ && queue_.count == 0) decode_pending_locked();
        }
        return hr;
    }

private:
    void close_decoder_locked() {
        if (dec_) {
            NeAACDecClose(dec_);
            dec_ = nullptr;
        }
    }

    // A new decoder for this AudioSpecificConfig, or null; `rate` and `ch` are what comes out of it.
    NeAACDecHandle open_decoder(uint8_t* asc, size_t asc_len, uint32_t& rate, uint32_t& ch) {
        NeAACDecHandle dec = NeAACDecOpen();
        if (!dec) return nullptr;
        NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(dec);
        cfg->outputFormat = FAAD_FMT_16BIT;
        cfg->defObjectType = LC;
        cfg->downMatrix = 0;
        NeAACDecSetConfiguration(dec, cfg);

        unsigned long r = 0;
        unsigned char c = 0;
        if (NeAACDecInit2(dec, asc, static_cast<unsigned long>(asc_len), &r, &c) < 0 || !r || !c) {
            if (err_logged_++ < 3) say("[pntaac-dec] NeAACDecInit2 failed asc=%02x%02x", asc[0], asc[1]);
            NeAACDecClose(dec);
            return nullptr;
        }
        rate = static_cast<uint32_t>(r);
        ch = static_cast<uint32_t>(c);
        return dec;
    }

    // The same in place of the decoder there is, which stays when there is none for `asc`.
    bool init_decoder_locked(uint8_t* asc, size_t asc_len, uint32_t& rate, uint32_t& ch) {
        NeAACDecHandle dec = open_decoder(asc, asc_len, rate, ch);
        if (!dec) return false;
        close_decoder_locked();
        dec_ = dec;
        core_asc_[0] = asc[0];
        core_asc_[1] = asc[1];
        return true;
    }

    // Mono and stereo can be made from each other; any other number of channels must be the one agreed on.
    bool fits_output(uint32_t rate, uint32_t ch) const {
        return rate == out_rate_ && (ch == out_channels_ || (ch <= 2 && out_channels_ <= 2));
    }

    // An ADTS header names the format of its frame, and it is right where the media type is not (HE-AAC with the rate that
    // comes out, a file made of two). The decoder begins anew for another format; false if what comes out would not be what
    // was agreed on with the caller, and then the frame is skipped.
    bool follow_adts_locked(const pntaac::AdtsFrame& f) {
        uint8_t aot = 0;
        uint32_t rate = 0, ch = 0;
        const uint32_t frame_rate = pntaac::sample_rate_from_index(f.freq_index);
        const uint32_t frame_ch = pntaac::channel_count_from_config(f.chan_cfg);
        if (!f.chan_cfg) return true;  // the channels are described in the frame itself
        if (pntaac::parse_audio_specific_config(core_asc_, sizeof core_asc_, aot, rate, ch) && rate == frame_rate &&
            ch == frame_ch)
            return true;
        uint8_t asc[2];
        pntaac::make_audio_specific_config(f.audio_object_type, frame_rate, frame_ch, asc);
        if (init_decoder_locked(asc, sizeof asc, rate, ch) && fits_output(rate, ch)) return true;
        init_decoder_locked(in_desc_.asc, in_desc_.asc_len, rate, ch);
        return false;
    }

    // Decodes the whole frames in pending_. When the queue is full the rest stays there (more_), until it is empty again.
    HRESULT decode_pending_locked() {
        more_ = false;
        for (;;) {
            if (queue_.full()) return more_ = true, S_OK;
            pntaac::AdtsFrame f{};
            const auto status = pntaac::parse_adts_frame(pending_.front(), pending_.size(), f);
            if (status != pntaac::AdtsStatus::Ok) {
                pending_.consume(status == pntaac::AdtsStatus::NoSync ? pending_.size() : f.offset);
                return S_OK;
            }
            bool ok = true;
            const bool one = f.num_raw_blocks == 1;
            if (one && follow_adts_locked(f)) {
                ok = decode_raw_au_locked(pending_.front() + f.offset + f.header_len, static_cast<uint32_t>(f.payload_len));
            } else {
                if (err_logged_++ < 3)
                    say("[pntaac-dec] skipping ADTS frame: %u raw data blocks, rate index %u, channels %u", f.num_raw_blocks,
                        f.freq_index, f.chan_cfg);
                if (has_next_time_)
                    next_time_ += frames_to_hns(1024u * f.num_raw_blocks, pntaac::sample_rate_from_index(f.freq_index));
            }
            pending_.consume(f.offset + f.frame_len);
            if (!ok) return E_OUTOFMEMORY;
        }
    }

    // One access unit into the queue. False only when memory is short; a damaged frame is skipped.
    bool decode_raw_au_locked(uint8_t* bytes, uint32_t len) {
        if (!dec_) return false;
        NeAACDecFrameInfo info{};
        void* decoded = NeAACDecDecode(dec_, &info, bytes, len);
        if (info.error != 0) {
            if (err_logged_++ < 3)
                say("[pntaac-dec] decode error=%u (%s) len=%u", info.error, NeAACDecGetErrorMessage(info.error), len);
            return true;  // skip corrupt frame instead of aborting playback
        }
        if (!decoded || info.samples == 0 || info.channels == 0) return true;  // priming frame

        const uint32_t ch = info.channels;
        if (!fits_output(static_cast<uint32_t>(info.samplerate), ch)) {
            if (err_logged_++ < 3)
                say("[pntaac-dec] skipping frame: %u Hz, %u channels", static_cast<unsigned>(info.samplerate), ch);
            return true;
        }
        const uint32_t frames = static_cast<uint32_t>(info.samples) / ch;
        const uint32_t samples = frames * out_channels_;
        const LONGLONG dur = frames_to_hns(frames, out_rate_);
        const int16_t* s16 = static_cast<const int16_t*>(decoded);

        // AAC puts the centre first; Windows wants the order of the bits in the channel mask.
        uint8_t from[64];
        for (uint32_t i = 0; i < ch; ++i) from[i] = static_cast<uint8_t>(i);
        if (ch > 2) {
            static constexpr uint8_t kPlace[10] = {9, 2, 0, 1, 7, 8, 4, 5, 6, 3};  // by FAAD2's *_CHANNEL_*
            auto place = [&](uint8_t c) { return info.channel_position[c] < 10 ? kPlace[info.channel_position[c]] : 9; };
            for (uint32_t i = 1; i < ch; ++i)
                for (uint32_t k = i; k > 0 && place(from[k]) < place(from[k - 1]); --k) {
                    const uint8_t t = from[k];
                    from[k] = from[k - 1];
                    from[k - 1] = t;
                }
        }

        const uint32_t out_bytes = samples * (out_float_ ? 4u : 2u);
        uint8_t* tmp = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), 0, out_bytes));
        if (!tmp) return false;
        for (uint32_t i = 0; i < samples; ++i) {
            int v;
            if (ch == out_channels_) v = s16[i - i % ch + from[i % ch]];
            else if (ch == 1) v = s16[i / 2];
            else v = (s16[2 * i] + s16[2 * i + 1]) / 2;
            if (out_float_) reinterpret_cast<float*>(tmp)[i] = static_cast<float>(v) * (1.0f / 32768.0f);
            else reinterpret_cast<int16_t*>(tmp)[i] = static_cast<int16_t>(v);
        }
        const bool ok = queue_.push(tmp, out_bytes, next_time_, dur, has_next_time_, disc_);
        HeapFree(GetProcessHeap(), 0, tmp);
        if (ok) disc_ = false;
        if (ok && has_next_time_) next_time_ += dur;
        return ok;
    }

    HRESULT make_pcm_type(bool is_float, IMFMediaType** out) {
        IMFMediaType* mt = nullptr;
        HRESULT hr = g_mf.create_media_type(&mt);
        if (FAILED(hr)) return hr;
        const uint32_t bits = is_float ? 32u : 16u;
        const uint32_t align = out_channels_ * (bits / 8u);
        mt->SetGUID(kMtMajorType, kMajorAudio);
        mt->SetGUID(kMtSubtype, is_float ? kSubtypeFloat : kSubtypePcm);
        mt->SetUINT32(kMtAllSamplesIndependent, 1);
        mt->SetUINT32(kMtFixedSizeSamples, 1);
        mt->SetUINT32(kMtSampleSize, align);
        mt->SetUINT32(kMtAudioNumChannels, out_channels_);
        mt->SetUINT32(kMtAudioSamplesPerSecond, out_rate_);
        mt->SetUINT32(kMtAudioBitsPerSample, bits);
        mt->SetUINT32(kMtAudioBlockAlignment, align);
        mt->SetUINT32(kMtAudioAvgBytesPerSecond, out_rate_ * align);
        mt->SetUINT32(kMtAudioChannelMask, default_channel_mask(out_channels_));
        *out = mt;
        return S_OK;
    }

    void reset_state_locked() {
        queue_.clear();
        pending_.clear();
        next_time_ = 0;
        has_next_time_ = false;
        more_ = disc_ = false;
        err_logged_ = 0;
    }

    volatile LONG ref_ = 1;
    CRITICAL_SECTION cs_{};
    IMFAttributes* attrs_ = nullptr;
    IMFMediaType* in_type_ = nullptr;
    IMFMediaType* out_type_ = nullptr;
    NeAACDecHandle dec_ = nullptr;

    AacInputDesc in_desc_{};
    uint32_t in_payload_type_ = 0;
    bool in_payload_auto_ = true;
    uint32_t out_rate_ = 48000;
    uint32_t out_channels_ = 2;
    bool out_float_ = true;
    int err_logged_ = 0;

    ByteBuf pending_;
    FrameQueue queue_;
    LONGLONG next_time_ = 0;
    bool has_next_time_ = false;
    bool more_ = false;        // the queue was full: pending_ still has whole frames
    bool disc_ = false;        // the next frame is the first after a gap
    uint8_t core_asc_[2]{};    // what dec_ was made for
};

template <typename T, const char* Tag>
class Factory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (same_guid(riid, kIidUnknown) || same_guid(riid, kIidClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    // The object is static; a reference to it only keeps the DLL loaded (DllCanUnloadNow).
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&g_objects), 2; }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&g_objects), 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* mft = new T();
        if (!mft) return E_OUTOFMEMORY;
        HRESULT hr = mft->QueryInterface(riid, ppv);
        mft->Release();
        if (FAILED(hr)) say("[pntaac-%s] CreateInstance failed: %08x", Tag, static_cast<unsigned>(hr));
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        lock ? InterlockedIncrement(&g_objects) : InterlockedDecrement(&g_objects);
        return S_OK;
    }
};

constexpr char kRemuxTag[] = "remux";
constexpr char kDecTag[] = "dec";
Factory<AacRemuxerMft, kRemuxTag> g_remux_factory;
Factory<AacDecoderMft, kDecTag> g_dec_factory;

}  // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD, void*) { return TRUE; }

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (ppv) *ppv = nullptr;
    if (same_guid(clsid, kClsidAacRemuxer)) return g_remux_factory.QueryInterface(riid, ppv);
    if (same_guid(clsid, kClsidAacDecoder)) return g_dec_factory.QueryInterface(riid, ppv);
    return CLASS_E_CLASSNOTAVAILABLE;
}

extern "C" HRESULT WINAPI DllCanUnloadNow() { return g_objects ? S_FALSE : S_OK; }
