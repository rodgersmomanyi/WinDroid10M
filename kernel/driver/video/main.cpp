// pntvideo.dll: H.264 for Media Foundation by the phone (driver/common/video.hpp). This file has the decoder and what a DLL with
// classes needs; encoder.cpp has the encoder. The kernel registers both as those to be preferred (src/nt/video.cpp), so that
// Photos, Movies & TV, the small pictures of Explorer, Camera's videos and every other program that uses Media Foundation come here,
// in the process of the program.
//
// The decoder looks synchronous from outside: ProcessOutput waits as long as the phone's has not taken what it was given, and
// says that more is needed as soon as it has.
#define INITGUID
#include "shared.hpp"

#include <initializer_list>

namespace {

constexpr CLSID kDecoder = {0xB7E2C95A, 0x4D18, 0x4F63, {0x9A, 0x7E, 0x0C, 0x51, 0xD8, 0x3F, 0x6B, 0x24}}, kEncoder = {0x5C0F8D3E, 0x91B6, 0x4A27, {0x8E, 0x4D, 0x7A, 0x2B, 0x16, 0xC9, 0xF0, 0x53}};
constexpr IID kQualityAdvise = {0xEC15E2E9, 0xE36B, 0x4F7C, {0x87, 0x58, 0x77, 0xD4, 0x52, 0xEF, 0x4C, 0xE7}};

// ---- the decoder -----------------------------------------------------------------------------

struct IQualityAdvise : IUnknown {  // IMFQualityAdvise, which zig's headers do not have
    virtual HRESULT STDMETHODCALLTYPE SetDropMode(MF_QUALITY_DROP_MODE) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetQualityLevel(MF_QUALITY_LEVEL) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDropMode(MF_QUALITY_DROP_MODE*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetQualityLevel(MF_QUALITY_LEVEL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE DropTime(LONGLONG) = 0;
};

class Decoder final : public IMFTransform, public IQualityAdvise {
public:
    Decoder() { InterlockedIncrement(&g_objects); }
    HRESULT init() { return MFCreateAttributes(attributes_.out(), 4); }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(id, kUnknown) || IsEqualIID(id, kTransform)) *out = static_cast<IMFTransform*>(this);
        else if (IsEqualIID(id, kQualityAdvise)) *out = static_cast<IQualityAdvise*>(this), played_ = true;
        else return *out = nullptr, E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&references_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG n = InterlockedDecrement(&references_);
        if (!n) {
            end();
            InterlockedDecrement(&g_objects);
            delete this;
        }
        return ULONG(n);
    }

    // IMFTransform: one stream in, one out
    HRESULT STDMETHODCALLTYPE GetStreamLimits(DWORD* in_least, DWORD* in_most, DWORD* out_least, DWORD* out_most) override {
        if (!in_least || !in_most || !out_least || !out_most) return E_POINTER;
        *in_least = *in_most = *out_least = *out_most = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamCount(DWORD* in, DWORD* out) override { return in && out ? *in = *out = 1, S_OK : E_POINTER; }
    HRESULT STDMETHODCALLTYPE GetStreamIDs(DWORD, DWORD*, DWORD, DWORD*) override { return E_NOTIMPL; }  // they are 0
    HRESULT STDMETHODCALLTYPE GetInputStreamInfo(DWORD id, MFT_INPUT_STREAM_INFO* i) override {
        if (!i) return E_POINTER;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        *i = {};
        i->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamInfo(DWORD id, MFT_OUTPUT_STREAM_INFO* i) override {
        if (!i) return E_POINTER;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        *i = {};
        i->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE;
        i->cbSize = bytes();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(IMFAttributes** out) override {
        if (!out) return E_POINTER;
        (*out = attributes_.get())->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetOutputStreamAttributes(DWORD, IMFAttributes**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetInputAvailableType(DWORD id, DWORD n, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (n) return MF_E_NO_MORE_TYPES;
        HRESULT hr = MFCreateMediaType(out);
        if (SUCCEEDED(hr)) hr = (*out)->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = (*out)->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetOutputAvailableType(DWORD id, DWORD n, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!in_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        return n ? MF_E_NO_MORE_TYPES : make_output(out);
    }
    HRESULT STDMETHODCALLTYPE SetInputType(DWORD id, IMFMediaType* t, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!t) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) end(), in_.reset(), out_.reset();
            return S_OK;
        }
        UINT32 width = 0, height = 0;
        if (!is(t, MFVideoFormat_H264) || !size_of(t, width, height)) return MF_E_INVALIDMEDIATYPE;
        if (!fits(width, height)) return MF_E_INVALIDMEDIATYPE;
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        end();
        in_.hold(t);
        small_ = false, quality_ = MF_QUALITY_NORMAL;
        if (width != width_ || height != height_) out_.reset();
        width_ = film_width_ = width, height_ = film_height_ = height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOutputType(DWORD id, IMFMediaType* t, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!t) {
            if (!(flags & MFT_SET_TYPE_TEST_ONLY)) out_.reset();
            return S_OK;
        }
        if (!in_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        UINT32 width = width_, height = height_;
        if (!is(t, MFVideoFormat_NV12) || (size_of(t, width, height) && (width != width_ || height != height_))) return MF_E_INVALIDMEDIATYPE;
        if (!(flags & MFT_SET_TYPE_TEST_ONLY)) out_.hold(t);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputCurrentType(DWORD id, IMFMediaType** out) override { return current(id, in_, out); }
    HRESULT STDMETHODCALLTYPE GetOutputCurrentType(DWORD id, IMFMediaType** out) override { return current(id, out_, out); }
    HRESULT STDMETHODCALLTYPE GetInputStatus(DWORD id, DWORD* flags) override {
        if (!flags) return E_POINTER;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        *flags = in_ && !draining_ ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return in_ ? S_OK : MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStatus(DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessMessage(MFT_MESSAGE_TYPE what, ULONG_PTR) override {
        Lock l(lock_);
        switch (what) {
            case MFT_MESSAGE_COMMAND_FLUSH:
                if (seat_) phone_.flush(), epoch_ = seat_->epoch;
                draining_ = false, headed_ = false, begun_ = 0;
                return S_OK;
            case MFT_MESSAGE_COMMAND_DRAIN:
                if (!seat_ || draining_) return S_OK;
                draining_ = true, ended_ = false;
                return S_OK;
            case MFT_MESSAGE_NOTIFY_END_STREAMING:
                end();
                return S_OK;
            case MFT_MESSAGE_SET_D3D_MANAGER:
                return E_NOTIMPL;  // the pictures are in memory
            default:
                return S_OK;
        }
    }
    HRESULT STDMETHODCALLTYPE ProcessInput(DWORD id, IMFSample* s, DWORD) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (!s) return E_POINTER;
        Lock l(lock_);
        if (!in_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (draining_) return MF_E_NOTACCEPTING;
        HRESULT hr = begin();
        if (SUCCEEDED(hr) && !headed_) hr = feed_head();
        if (FAILED(hr)) return hr;
        Ref<IMFMediaBuffer> buffer;
        BYTE* data = nullptr;
        DWORD bytes = 0;
        hr = s->ConvertToContiguousBuffer(buffer.out());
        if (SUCCEEDED(hr)) hr = buffer->Lock(&data, nullptr, &bytes);
        if (FAILED(hr)) return hr;
        Time t = {last_.at + last_.lasts, 0};
        s->GetSampleTime(&t.at);
        if (FAILED(s->GetSampleDuration(&t.lasts)) || t.lasts <= 0) t.lasts = usual_;
        if (bytes) hr = feed(Kind::Data, data, bytes, t.at);
        buffer->Unlock();
        if (SUCCEEDED(hr) && bytes) times_.add(last_ = t);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE ProcessOutput(DWORD, DWORD count, MFT_OUTPUT_DATA_BUFFER* o, DWORD* status) override {
        if (!o || !status) return E_POINTER;
        *status = 0;
        if (count != 1 || !o->pSample) return E_INVALIDARG;
        if (o->dwStreamID) return MF_E_INVALIDSTREAMNUMBER;
        o->dwStatus = 0, o->pEvents = nullptr;
        Lock l(lock_);
        if (!in_ || !out_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (!seat_) return draining_ = false, MF_E_TRANSFORM_NEED_MORE_INPUT;
        for (const ULONGLONG since = GetTickCount64();;) {
            const UINT32 turn = seat_->back;
            if (seat_->state == State::Failed) return fail("the phone cannot decode this film");
            if (draining_ && !ended_) ended_ = SUCCEEDED(feed(Kind::End, nullptr, 0, 0));
            if (seat_->given.load(std::memory_order_acquire) > taken_) {
                const Picture p = seat_->pictures[(taken_ + 1) % video::kPlaces];
                if (p.epoch != epoch_) {  // from before a jump
                    phone_.take(++taken_);
                    continue;
                }
                if (!p.width) {  // the last one was before this
                    phone_.take(++taken_);
                    draining_ = false, headed_ = false;
                    return MF_E_TRANSFORM_NEED_MORE_INPUT;
                }
                if (is_too_soon(p.time)) {
                    phone_.take(++taken_);
                    continue;
                }
                if (p.width != width_ || p.height != height_) {  // they are small from now on, or the file has said something else
                    say("[video] film %u: pictures of %u x %u instead of %u x %u", film_, p.width, p.height, width_, height_);
                    if (UINT64(p.width) * p.height * 3 / 2 > seat_->place) return fail("its pictures are too large");
                    width_ = p.width, height_ = p.height;
                    out_.reset();
                    o->dwStatus = MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
                    return MF_E_TRANSFORM_STREAM_CHANGE;
                }
                const HRESULT hr = give(p, o->pSample);
                if (SUCCEEDED(hr)) phone_.take(++taken_), handed(p.time);
                return hr;
            }
            // The phone's decoder takes no more than it can use. As long as it does, more can come.
            if (!draining_ && seat_->eaten == seat_->fed) return MF_E_TRANSFORM_NEED_MORE_INPUT;
            if (GetTickCount64() - since > kPatience) return fail("the phone does not answer");
            phone_.wait(turn);
        }
    }

    // IMFQualityAdvise. When Windows cannot draw every picture in time it wants fewer. If that does not help soon, or when it is
    // more than about a second late, it has the file give only the pictures that a film can begin at, one in some seconds.
    HRESULT STDMETHODCALLTYPE SetDropMode(MF_QUALITY_DROP_MODE m) override {
        if (UINT32(m) >= kModes) return MF_E_NO_MORE_DROP_MODES;
        Lock l(lock_);
        if (m < drop_ && begun_) begun_ = 1;
        drop_ = m;
        calm_ = GetTickCount64();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDropMode(MF_QUALITY_DROP_MODE* m) override {
        if (!m) return E_POINTER;
        Lock l(lock_);
        return *m = MF_QUALITY_DROP_MODE(drop_), S_OK;
    }
    // Before that it wants to have them less good. Then they get half the width and height until the film ends.
    HRESULT STDMETHODCALLTYPE SetQualityLevel(MF_QUALITY_LEVEL q) override {
        Lock l(lock_);
        if (q > MF_QUALITY_NORMAL_MINUS_1 || (q && !quality_ && (small_ || !is_large()))) return MF_E_NO_MORE_QUALITY_LEVELS;
        quality_ = q;
        if (q && !small_) shrink();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetQualityLevel(MF_QUALITY_LEVEL* q) override {
        if (!q) return E_POINTER;
        Lock l(lock_);
        return *q = quality_, S_OK;
    }
    HRESULT STDMETHODCALLTYPE DropTime(LONGLONG) override { return MF_E_DROPTIME_NOT_SUPPORTED; }

private:
    static constexpr UINT32 kLarge = 1281;  // a side of a film whose pictures can be made small
    static constexpr UINT32 kModes = 6;     // MF_DROP_MODE_NONE to _5
    // For each mode the least time from one picture to the next, in 100 ns: 15 in a second, 10, 7.5, 5, 4, 3.
    static constexpr LONGLONG kLeast[kModes + 1] = {0, 666667, 1000000, 1333333, 2000000, 2500000, 3333333};

    HRESULT current(DWORD id, const Ref<IMFMediaType>& t, IMFMediaType** out) {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!t) return MF_E_TRANSFORM_TYPE_NOT_SET;
        (*out = t.get())->AddRef();
        return S_OK;
    }
    // Windows brings each picture to the size of the screen with the processor (msvproc.dll), also when the GPU draws: a Pixel 10
    // manages some 8 in a second. Windows itself notices that late, and then leaps (SetDropMode()), so we look ourselves. When
    // the film falls behind the clock there is a small leap to where it should be. When that happens twice in a short time the
    // pictures become small, and the next time fewer, until it has kept up for a while. Without the GPU, when WARP has work with
    // them as well, it begins with small ones and 15 in a second. It is the time between them that counts: of a film with few
    // pictures none is lost.
    bool is_too_soon(UINT64 time) const {
        const LONGLONG since = LONGLONG(time) - handed_;
        const UINT32 mode = drop_ + careful_;
        return begun_ && since >= 0 && (since < kLeast[mode < kModes ? mode : kModes] - 10000 || since < leap_);
    }
    void handed(UINT64 time) {
        const ULONGLONG now = GetTickCount64();
        const LONGLONG at = LONGLONG(time), late = LONGLONG(now & 0xFFFFFFFFFF) * 10000 - at;  // it is by how much this grows that counts
        const LONGLONG much = 2 * (at - handed_) > 1500000 ? 2 * (at - handed_) : 1500000;
        leap_ = 0;
        // It fills its queue, or was at rest. Pictures that are closer together make the same queue shorter: then anew.
        if (++begun_ <= 5 || now - handed_when_ > 700) {
            least_late_ = late, calm_ = now;
        } else if (played_ && late - least_late_ > much) {
            if (now - calm_ < 1500) {
                if (!small_ && is_large()) shrink();
                else if (careful_ < kModes) ++careful_;
            }
            if (now - eased_ < 3000 && patience_ < 60000) patience_ *= 2;  // that was too early
            leap_ = late - least_late_, calm_ = now;
        } else if (late < least_late_) {
            if (least_late_ - late > 500000) calm_ = now;  // it still catches up
            least_late_ = late;
        } else if (careful_ && !drop_ && now - calm_ > patience_) {
            --careful_;
            calm_ = eased_ = now, begun_ = 1;
        }
        handed_ = at, handed_when_ = now;
    }
    void shrink() {
        small_ = true;
        if (seat_) phone_.make_small();
    }
    bool is_large() const { return film_width_ >= kLarge || film_height_ >= kLarge; }
    UINT32 bytes() const { return width_ * height_ * 3 / 2; }

    HRESULT make_output(IMFMediaType** out) const {
        HRESULT hr = MFCreateMediaType(out);
        if (FAILED(hr)) return hr;
        IMFMediaType& t = **out;
        // What the file says of the pictures and the phone does not change.
        for (const GUID& k : {MF_MT_FRAME_RATE, MF_MT_PIXEL_ASPECT_RATIO, MF_MT_VIDEO_ROTATION, MF_MT_VIDEO_NOMINAL_RANGE, MF_MT_YUV_MATRIX, MF_MT_VIDEO_PRIMARIES,
                              MF_MT_TRANSFER_FUNCTION, MF_MT_VIDEO_CHROMA_SITING}) {
            PROPVARIANT v = {};
            if (SUCCEEDED(in_->GetItem(k, &v))) t.SetItem(k, v);  // numbers: nothing to free
        }
        t.SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        t.SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        t.SetUINT64(MF_MT_FRAME_SIZE, UINT64(width_) << 32 | height_);
        t.SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        t.SetUINT32(MF_MT_DEFAULT_STRIDE, width_);
        t.SetUINT32(MF_MT_SAMPLE_SIZE, bytes());
        t.SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
        return t.SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    }

    // The film's seat, when the first piece of it comes: who only asks what can be decoded needs none.
    HRESULT begin() {
        if (seat_) return seat_->state == State::Failed ? fail("the phone cannot decode this film") : S_OK;
        Film f = {};
        const HRESULT hr = phone_.start({film_width_, film_height_, {}}, f);
        if (FAILED(hr)) return say("[video] a film of %u x %u does not start: %08x", film_width_, film_height_, UINT32(hr)), hr;
        seat_ = reinterpret_cast<const Seat*>(f.memory), film_ = f.film;
        const bool slow = played_ && !f.gpu;
        careful_ = slow, patience_ = 3000, eased_ = 0;
        if (slow && is_large()) small_ = true;
        if (small_) phone_.make_small();
        epoch_ = seat_->epoch, taken_ = 0, last_ = {}, headed_ = draining_ = false, begun_ = 0;
        UINT64 rate = 0, lasts = 0;
        usual_ = SUCCEEDED(in_->GetUINT64(MF_MT_FRAME_RATE, &rate)) && SUCCEEDED(MFFrameRateToAverageTimePerFrame(UINT32(rate >> 32), UINT32(rate), &lasts)) && lasts
                     ? LONGLONG(lasts) : 333333;
        return S_OK;
    }
    void end() {
        if (seat_) phone_.stop();
        seat_ = nullptr, draining_ = false;
    }
    HRESULT fail(const char* why) {
        say("[video] film %u: %s", film_, why);
        return E_FAIL;
    }
    HRESULT feed(Kind kind, const BYTE* data, UINT32 n, LONGLONG at) {
        const HRESULT hr = phone_.feed({UINT64(ULONG_PTR(data)), UINT64(at), n, kind});
        return hr == HRESULT_FROM_WIN32(ERROR_BUSY) ? MF_E_NOTACCEPTING : hr;
    }
    // The parameter sets, which the file has apart from the pictures. Again after each jump.
    HRESULT feed_head() {
        UINT32 n = 0;
        HRESULT hr = in_->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &n);
        if (SUCCEEDED(hr) && n) {
            auto* head = new BYTE[n];
            hr = in_->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, head, n, nullptr);
            if (SUCCEEDED(hr)) hr = feed(Kind::Head, head, n, 0);
            delete[] head;
            if (FAILED(hr)) return hr;
        }
        headed_ = true;
        return S_OK;
    }

    HRESULT give(const Picture& p, IMFSample* to) const {
        Ref<IMFMediaBuffer> buffer;
        Ref<IMF2DBuffer> rows;
        HRESULT hr = to->GetBufferByIndex(0, buffer.out());
        if (FAILED(hr)) return hr;
        const BYTE* from = reinterpret_cast<const BYTE*>(seat_) + video::kPicturesAt + (taken_ + 1) % video::kPlaces * seat_->place;
        BYTE* at = nullptr;
        LONG pitch = 0;
        const UINT32 lines = height_ * 3 / 2;
        if (SUCCEEDED(buffer->QueryInterface(k2DBuffer, reinterpret_cast<void**>(rows.out()))) && SUCCEEDED(rows->Lock2D(&at, &pitch))) {
            if (pitch == LONG(width_)) memcpy(at, from, bytes());
            else for (UINT32 y = 0; y < lines; ++y) memcpy(at + LONG(y) * pitch, from + y * width_, width_);
            rows->Unlock2D();
            DWORD whole = 0;
            if (SUCCEEDED(rows->GetContiguousLength(&whole))) buffer->SetCurrentLength(whole);
        } else {
            DWORD room = 0;
            hr = buffer->Lock(&at, &room, nullptr);
            if (FAILED(hr)) return hr;
            if (room >= bytes()) memcpy(at, from, bytes());
            buffer->Unlock();
            if (room < bytes()) return MF_E_BUFFERTOOSMALL;
            buffer->SetCurrentLength(bytes());
        }
        const Time t = times_.of(LONGLONG(p.time), usual_);
        to->SetSampleTime(t.at);
        to->SetSampleDuration(t.lasts);
        return to->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
    }

    LONG references_ = 1;
    SRWLOCK lock_ = SRWLOCK_INIT;
    Ref<IMFAttributes> attributes_;
    Ref<IMFMediaType> in_, out_;
    UINT32 width_ = 0, height_ = 0;            // of the pictures
    UINT32 film_width_ = 0, film_height_ = 0;  // as the file says
    Phone phone_;
    const Seat* seat_ = nullptr;
    UINT32 film_ = 0, epoch_ = 0;
    UINT64 taken_ = 0;
    MF_QUALITY_LEVEL quality_ = MF_QUALITY_NORMAL;
    bool played_ = false;                    // and not only read: a player asks how the quality can be changed
    bool small_ = false;                     // the pictures are to be
    UINT32 drop_ = 0, careful_ = 0;          // the mode that Windows wants, and what we add
    UINT32 begun_ = 0;                       // pictures handed on since the beginning or a jump, or since there are more again
    LONGLONG handed_ = 0;                    // the time of the last one in the film
    LONGLONG leap_ = 0, least_late_ = 0;     // how much comes after it that is not wanted; handed() has the rest
    ULONGLONG handed_when_ = 0, calm_ = 0, eased_ = 0, patience_ = 3000;  // ms
    bool headed_ = false;                    // the phone has the parameter sets
    bool draining_ = false, ended_ = false;  // the rest is wanted; the phone knows
    Times times_;                            // of the pieces
    Time last_ = {};
    LONGLONG usual_ = 333333;                // how long a picture is to be seen if the file does not say it
};

IUnknown* make_decoder() {
    auto* d = new Decoder;
    if (SUCCEEDED(d->init())) return static_cast<IMFTransform*>(d);
    d->Release();
    return nullptr;
}

class Factory final : public IClassFactory {
public:
    explicit constexpr Factory(IUnknown* (*make)()) : make_(make) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (!IsEqualIID(id, kUnknown) && !IsEqualIID(id, kClassFactory)) return *out = nullptr, E_NOINTERFACE;
        *out = static_cast<IClassFactory*>(this);
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        IUnknown* one = make_();
        if (!one) return E_OUTOFMEMORY;
        const HRESULT hr = one->QueryInterface(id, out);
        one->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override { return lock ? InterlockedIncrement(&g_objects) : InterlockedDecrement(&g_objects), S_OK; }
private:
    IUnknown* (*make_)();
};
Factory g_decoders(make_decoder), g_encoders(make_encoder);

}  // namespace

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID id, void** out) {
    if (out) *out = nullptr;
    if (IsEqualCLSID(c, kDecoder)) return g_decoders.QueryInterface(id, out);
    return IsEqualCLSID(c, kEncoder) ? g_encoders.QueryInterface(id, out) : CLASS_E_CLASSNOTAVAILABLE;
}
extern "C" HRESULT WINAPI DllCanUnloadNow() { return g_objects ? S_FALSE : S_OK; }
