// What our decoder and our encoder for Media Foundation have in common: the way to the kernel, and small helpers.
#pragma once
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <objbase.h>

#include <stdarg.h>
#include <stdio.h>

#include "../common/video.hpp"

extern "C" __declspec(dllimport) long NtDisplayString(void*);

using video::Feed, video::Film, video::Job, video::Kind, video::Order, video::Picture, video::Piece, video::Seat, video::Shot, video::State, video::Wish;

inline constexpr IID kUnknown = {0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}}, kClassFactory = {1, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
inline constexpr IID kTransform = {0xBF94C121, 0x5B05, 0x4E6F, {0x80, 0x00, 0xBA, 0x59, 0x89, 0x61, 0x41, 0x4D}};
inline constexpr IID k2DBuffer = {0x7DC9D5F9, 0x9ED9, 0x44EC, {0x9B, 0xBF, 0x06, 0x00, 0xBB, 0x58, 0x9F, 0xBB}};
inline constexpr ULONGLONG kPatience = 10000;  // ms without anything from the phone

inline LONG g_objects;  // that exist

inline void say(const char* f, ...) {  // into the kernel's log
    char s[200];
    va_list a;
    va_start(a, f);
    const int n = vsnprintf(s, sizeof s, f, a);
    va_end(a);
    WCHAR w[sizeof s];
    USHORT i = 0;
    for (; i < n && s[i]; ++i) w[i] = WCHAR(s[i]);
    struct { USHORT size, room; WCHAR* text; } text = {USHORT(i * 2), USHORT(i * 2), w};
    NtDisplayString(&text);
}

template <typename T>
class Ref {
public:
    Ref() = default;
    ~Ref() { reset(); }
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    void reset() { if (p_) p_->Release(), p_ = nullptr; }
    T** out() { return reset(), &p_; }
    void hold(T* p) { if (p) p->AddRef(); reset(); p_ = p; }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_; }
private:
    T* p_ = nullptr;
};

struct Lock {
    explicit Lock(SRWLOCK& l) : l_(l) { AcquireSRWLockExclusive(&l_); }
    ~Lock() { ReleaseSRWLockExclusive(&l_); }
    SRWLOCK& l_;
};

// ---- the kernel's device ---------------------------------------------------------------------

class Phone {
public:
    ~Phone() { if (device_ != INVALID_HANDLE_VALUE) CloseHandle(device_); }
    HRESULT start(Wish w, Film& f) {
        if (device_ == INVALID_HANDLE_VALUE)
            device_ = CreateFileW(L"\\\\.\\PntVideo", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (device_ == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
        return ask(video::kStart, &w, sizeof w, &f, sizeof f);
    }
    HRESULT feed(const Feed& f) const { return ask(video::kFeed, &f, sizeof f); }
    HRESULT shoot(const Shot& s) const { return ask(video::kShot, &s, sizeof s); }
    void wait(UINT32 seen) const { ask(video::kWait, &seen, sizeof seen); }
    void take(UINT64 number) const { ask(video::kTake, &number, sizeof number); }
    void flush() const { ask(video::kFlush); }
    void make_small() const { ask(video::kSmall); }
    void stop() const { ask(video::kStop); }
private:
    HRESULT ask(uint32_t what, const void* in = nullptr, DWORD in_size = 0, void* out = nullptr, DWORD out_size = 0) const {
        DWORD n = 0;
        if (DeviceIoControl(device_, what, const_cast<void*>(in), in_size, out, out_size, &n, nullptr)) return S_OK;
        return HRESULT_FROM_WIN32(GetLastError());
    }
    HANDLE device_ = INVALID_HANDLE_VALUE;
};

// ---- media types and times -------------------------------------------------------------------

inline bool is(IMFMediaType* t, const GUID& format) {
    GUID major, sub;
    return SUCCEEDED(t->GetGUID(MF_MT_MAJOR_TYPE, &major)) && IsEqualGUID(major, MFMediaType_Video) && SUCCEEDED(t->GetGUID(MF_MT_SUBTYPE, &sub)) && IsEqualGUID(sub, format);
}
inline bool size_of(IMFMediaType* t, UINT32& width, UINT32& height) {
    UINT64 size = 0;
    if (FAILED(t->GetUINT64(MF_MT_FRAME_SIZE, &size))) return false;
    width = UINT32(size >> 32), height = UINT32(size);
    return true;
}
// Whether the pictures have a size that the phone can have, and that fits into the memory.
inline bool fits(UINT32 width, UINT32 height) {
    return width >= 16 && height >= 16 && width <= video::kMostSide && height <= video::kMostSide && width % 2 == 0 && height % 2 == 0 &&
           UINT64(width) * height * 3 / 2 <= video::kMostPlace;
}

struct Time {
    LONGLONG at, lasts;
};
// Of what went to the phone. It counts in microseconds, and cuts off what is less.
class Times {
public:
    void add(const Time& t) { all_[n_++ % ARRAYSIZE(all_)] = t; }
    Time of(LONGLONG at, LONGLONG usual) const {
        for (const Time& t : all_)
            if (t.lasts && t.at - at >= 0 && t.at - at < 10) return t;
        return {at, usual};
    }
private:
    Time all_[64] = {};
    UINT32 n_ = 0;
};

// What the encoder's file gives to the class factory in main.cpp.
IUnknown* make_encoder();
