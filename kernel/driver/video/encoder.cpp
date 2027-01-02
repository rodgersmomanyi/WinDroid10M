// The encoder for H.264: a transform of Media Foundation that has the phone encode (driver/common/video.hpp). Windows' own does it
// with the processor, in Camera even in translated code, and manages some 5 pictures of 1920 x 1080 a second on a Pixel 10.
//
// It begins at the phone as soon as it knows what is to come out, because the parameter sets belong to the type of that, and
// because Windows takes its own encoder if this one does not accept the type: so a phone that cannot do it does no harm.
// From outside it looks synchronous, but it runs behind: ProcessOutput says that more is needed as long as the phone has a free
// place, and waits only when it has none, or for the end.
#define INITGUID
#include "shared.hpp"

#include <icodecapi.h>
#include <initializer_list>

namespace {

constexpr GUID kGapSetting = {0x95F31B26, 0x95A4, 0x41AA, {0x93, 0x03, 0x24, 0x6A, 0x7F, 0xC6, 0xEE, 0xF1}};       // CODECAPI_AVEncMPVGOPSize
constexpr GUID kBitsSetting = {0xF7222374, 0x2144, 0x4815, {0xB5, 0x50, 0xA3, 0x7F, 0x8E, 0x12, 0xEE, 0x52}};      // CODECAPI_AVEncCommonMeanBitRate
constexpr GUID kKeySetting = {0x398C1B98, 0x8353, 0x475A, {0x9E, 0xF2, 0x8F, 0x26, 0x5D, 0x26, 0x03, 0x45}};       // CODECAPI_AVEncVideoForceKeyFrame
constexpr UINT32 k709 = 1, k601 = 2;  // MFVideoTransferMatrix

class Encoder final : public IMFTransform, public ICodecAPI {
public:
    Encoder() { InterlockedIncrement(&g_objects); }
    HRESULT init() { return MFCreateAttributes(attributes_.out(), 4); }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(id, kUnknown) || IsEqualIID(id, kTransform)) *out = static_cast<IMFTransform*>(this);
        else if (IsEqualIID(id, IID_ICodecAPI)) *out = static_cast<ICodecAPI*>(this);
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
            delete[] head_;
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
        Lock l(lock_);
        *i = {};
        i->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_INPUT_STREAM_FIXED_SAMPLE_SIZE;
        i->cbSize = width_ * height_ * 3 / 2;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamInfo(DWORD id, MFT_OUTPUT_STREAM_INFO* i) override {
        if (!i) return E_POINTER;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        *i = {};
        // Ours are as large as what is in them. A writer keeps many.
        i->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_OUTPUT_STREAM_PROVIDES_SAMPLES;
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
    HRESULT STDMETHODCALLTYPE GetOutputAvailableType(DWORD id, DWORD n, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        return n ? MF_E_NO_MORE_TYPES : make_type(MFVideoFormat_H264, out);
    }
    HRESULT STDMETHODCALLTYPE GetInputAvailableType(DWORD id, DWORD n, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!out_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (n) return MF_E_NO_MORE_TYPES;
        const HRESULT hr = make_type(MFVideoFormat_NV12, out);
        if (FAILED(hr)) return hr;
        for (const GUID& k : {MF_MT_FRAME_SIZE, MF_MT_FRAME_RATE, MF_MT_PIXEL_ASPECT_RATIO}) {
            PROPVARIANT v = {};
            if (SUCCEEDED(out_->GetItem(k, &v))) (*out)->SetItem(k, v);  // numbers: nothing to free
        }
        return (*out)->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    }
    HRESULT STDMETHODCALLTYPE SetOutputType(DWORD id, IMFMediaType* t, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        const bool only_asks = flags & MFT_SET_TYPE_TEST_ONLY;
        if (!t) {
            if (!only_asks) end(), in_.reset(), out_.reset();
            return S_OK;
        }
        UINT32 width = 0, height = 0;
        if (!is(t, MFVideoFormat_H264) || !size_of(t, width, height) || !fits(width, height)) return MF_E_INVALIDMEDIATYPE;
        if (only_asks) return S_OK;
        end();
        out_.reset();
        if (width != width_ || height != height_) in_.reset();
        width_ = width, height_ = height;
        Ref<IMFMediaType> mine;  // the parameter sets come into it
        HRESULT hr = MFCreateMediaType(mine.out());
        if (SUCCEEDED(hr)) hr = t->CopyAllItems(mine.get());
        if (FAILED(hr)) return hr;
        UINT64 rate = 0;
        order_ = {Job::Encode, 0, 30, 1, 0, 0, k601, 0};  // as our cameras give them, if the type does not say it
        if (SUCCEEDED(t->GetUINT64(MF_MT_FRAME_RATE, &rate)) && rate >> 32 && UINT32(rate)) order_.rate = UINT32(rate >> 32), order_.per = UINT32(rate);
        if (FAILED(t->GetUINT32(MF_MT_AVG_BITRATE, &order_.bits)) || !order_.bits) order_.bits = bits_;
        if (gap_ || FAILED(t->GetUINT32(MF_MT_MAX_KEYFRAME_SPACING, &order_.gap))) order_.gap = gap_;
        t->GetUINT32(MF_MT_MPEG2_PROFILE, &order_.profile);
        t->GetUINT32(MF_MT_YUV_MATRIX, &order_.matrix);
        out_.hold(mine.get());
        hr = begin();
        if (FAILED(hr)) out_.reset();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SetInputType(DWORD id, IMFMediaType* t, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        const bool only_asks = flags & MFT_SET_TYPE_TEST_ONLY;
        if (!t) {
            if (!only_asks) in_.reset();
            return S_OK;
        }
        if (!out_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        UINT32 width = width_, height = height_;
        if (!is(t, MFVideoFormat_NV12) || (size_of(t, width, height) && (width != width_ || height != height_))) return MF_E_INVALIDMEDIATYPE;
        if (only_asks) return S_OK;
        in_.hold(t);
        INT32 row = 0;
        pitch_ = SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, reinterpret_cast<UINT32*>(&row))) && row >= INT32(width_) ? row : INT32(width_);
        // The film says with which matrix its colours were made. If nobody does, large pictures have that of HD television.
        UINT32 matrix = height_ > 576 ? k709 : k601;
        if (FAILED(t->GetUINT32(MF_MT_YUV_MATRIX, &matrix))) out_->GetUINT32(MF_MT_YUV_MATRIX, &matrix);
        if (matrix == order_.matrix || (matrix != k709 && matrix != k601)) return S_OK;
        order_.matrix = matrix;
        end();
        return begin();
    }
    HRESULT STDMETHODCALLTYPE GetInputCurrentType(DWORD id, IMFMediaType** out) override { return current(id, in_, out); }
    HRESULT STDMETHODCALLTYPE GetOutputCurrentType(DWORD id, IMFMediaType** out) override { return current(id, out_, out); }
    HRESULT STDMETHODCALLTYPE GetInputStatus(DWORD id, DWORD* flags) override {
        if (!flags) return E_POINTER;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        *flags = in_ && !draining_ && (!seat_ || has_place()) ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return in_ ? S_OK : MF_E_TRANSFORM_TYPE_NOT_SET;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStatus(DWORD* flags) override {
        if (!flags) return E_POINTER;
        Lock l(lock_);
        *flags = seat_ && seat_->given.load(std::memory_order_acquire) > taken_ ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessEvent(DWORD, IMFMediaEvent*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessMessage(MFT_MESSAGE_TYPE what, ULONG_PTR) override {
        Lock l(lock_);
        switch (what) {
            case MFT_MESSAGE_COMMAND_FLUSH:
                if (seat_) phone_.flush(), epoch_ = seat_->epoch;
                draining_ = false;
                return S_OK;
            case MFT_MESSAGE_COMMAND_DRAIN:
                if (seat_ && !draining_) draining_ = true, ended_ = false;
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
        if (!in_ || !out_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (draining_) return MF_E_NOTACCEPTING;
        HRESULT hr = seat_ ? S_OK : begin();
        if (FAILED(hr)) return hr;
        if (!has_place()) return MF_E_NOTACCEPTING;
        Time t = {last_.at + last_.lasts, 0};
        s->GetSampleTime(&t.at);
        if (FAILED(s->GetSampleDuration(&t.lasts)) || t.lasts <= 0) t.lasts = usual_;
        hr = shoot(s, t.at);
        if (SUCCEEDED(hr)) times_.add(last_ = t), key_ = false;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE ProcessOutput(DWORD, DWORD count, MFT_OUTPUT_DATA_BUFFER* o, DWORD* status) override {
        if (!o || !status) return E_POINTER;
        *status = 0;
        if (count != 1) return E_INVALIDARG;
        if (o->dwStreamID) return MF_E_INVALIDSTREAMNUMBER;
        o->dwStatus = 0, o->pEvents = nullptr;
        Lock l(lock_);
        if (!in_ || !out_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (!seat_) return draining_ = false, MF_E_TRANSFORM_NEED_MORE_INPUT;
        for (const ULONGLONG since = GetTickCount64();;) {
            const UINT32 turn = seat_->back;
            if (seat_->state == State::Failed) return fail("the phone cannot go on with this film");
            if (draining_ && !ended_) ended_ = SUCCEEDED(phone_.shoot({}));
            Piece p;
            while (next(p)) {
                if (p.epoch != epoch_ || p.kind == Kind::Head) {
                    pass(p);
                    continue;
                }
                if (p.kind == Kind::End) {
                    pass(p);
                    draining_ = false;
                    return MF_E_TRANSFORM_NEED_MORE_INPUT;
                }
                const HRESULT hr = give(p, *o);
                if (SUCCEEDED(hr)) pass(p);
                return hr;
            }
            if (!draining_ && has_place()) return MF_E_TRANSFORM_NEED_MORE_INPUT;
            if (GetTickCount64() - since > kPatience) return fail("the phone does not answer");
            phone_.wait(turn);
        }
    }

    // ICodecAPI. What the phone's encoder has no use for is accepted all the same: Windows gives up an encoder that refuses a setting.
    HRESULT STDMETHODCALLTYPE IsSupported(const GUID* id) override { return !id ? E_POINTER : *id == kGapSetting || *id == kBitsSetting || *id == kKeySetting ? S_OK : E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE IsModifiable(const GUID* id) override { return IsSupported(id); }
    HRESULT STDMETHODCALLTYPE GetParameterRange(const GUID*, VARIANT*, VARIANT*, VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParameterValues(const GUID*, VARIANT**, ULONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDefaultValue(const GUID*, VARIANT*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetValue(const GUID* id, VARIANT* v) override {
        if (!id || !v) return E_POINTER;
        Lock l(lock_);
        if (*id != kGapSetting && *id != kBitsSetting) return E_NOTIMPL;
        *v = {};
        v->vt = VT_UI4, v->ulVal = *id == kGapSetting ? gap_ : bits_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetValue(const GUID* id, VARIANT* v) override {
        if (!id || !v) return E_POINTER;
        Lock l(lock_);
        if (*id != kGapSetting && *id != kBitsSetting && *id != kKeySetting) return S_OK;
        if (v->vt != VT_UI4) return E_INVALIDARG;
        if (*id == kKeySetting) key_ = v->ulVal != 0;
        else (*id == kGapSetting ? gap_ : bits_) = v->ulVal;  // from the next film on
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE RegisterForEvent(const GUID*, LONG_PTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnregisterForEvent(const GUID*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetAllDefaults() override {
        Lock l(lock_);
        return gap_ = bits_ = 0, key_ = false, S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetValueWithNotify(const GUID* id, VARIANT* v, GUID** changed, ULONG* count) override {
        if (changed) *changed = nullptr;
        if (count) *count = 0;
        return SetValue(id, v);
    }
    HRESULT STDMETHODCALLTYPE SetAllDefaultsWithNotify(GUID** changed, ULONG* count) override {
        if (changed) *changed = nullptr;
        if (count) *count = 0;
        return SetAllDefaults();
    }
    HRESULT STDMETHODCALLTYPE GetAllSettings(IStream*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetAllSettings(IStream*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetAllSettingsWithNotify(IStream*, GUID**, ULONG*) override { return E_NOTIMPL; }

private:
    static HRESULT make_type(const GUID& format, IMFMediaType** out) {
        HRESULT hr = MFCreateMediaType(out);
        if (SUCCEEDED(hr)) hr = (*out)->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(hr)) hr = (*out)->SetGUID(MF_MT_SUBTYPE, format);
        return hr;
    }
    HRESULT current(DWORD id, const Ref<IMFMediaType>& t, IMFMediaType** out) {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        Lock l(lock_);
        if (!t) return MF_E_TRANSFORM_TYPE_NOT_SET;
        (*out = t.get())->AddRef();
        return S_OK;
    }

    // A seat, and the parameter sets, which stand at its beginning as soon as the phone's encoder is there.
    HRESULT begin() {
        Film f = {};
        HRESULT hr = phone_.start({width_, height_, order_}, f);
        if (FAILED(hr)) return say("[video] a film of %u x %u cannot be made: %08x", width_, height_, UINT32(hr)), MF_E_INVALIDMEDIATYPE;
        seat_ = reinterpret_cast<const Seat*>(f.memory), film_ = f.film;
        epoch_ = seat_->epoch, taken_ = 0, last_ = {}, draining_ = false;
        UINT64 lasts = 0;
        usual_ = SUCCEEDED(MFFrameRateToAverageTimePerFrame(order_.rate, order_.per, &lasts)) && lasts ? LONGLONG(lasts) : 333333;
        Piece p;
        for (const ULONGLONG since = GetTickCount64(); !next(p);) {
            const UINT32 turn = seat_->back;
            const bool late = GetTickCount64() - since > kPatience;
            if (seat_->state != State::Failed && !late) {
                phone_.wait(turn);
                continue;
            }
            fail(late ? "the phone does not answer" : "the phone cannot make it");
            end();
            return MF_E_INVALIDMEDIATYPE;
        }
        delete[] head_;
        head_ = new BYTE[head_bytes_ = p.kind == Kind::Head ? p.bytes : 0];
        if (head_bytes_) {
            read(taken_ + sizeof p, head_, head_bytes_);
            pass(p);
            hr = out_->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER, head_, head_bytes_);
        }
        return hr;
    }
    void end() {
        if (seat_) phone_.stop();
        seat_ = nullptr, draining_ = false;
    }
    HRESULT fail(const char* why) {
        say("[video] film %u: %s", film_, why);
        return E_FAIL;
    }
    bool has_place() const { return seat_->fed - seat_->eaten < video::kPlaces; }

    HRESULT shoot(IMFSample* s, LONGLONG at) {
        Ref<IMFMediaBuffer> buffer;
        Ref<IMF2DBuffer> rows;
        DWORD parts = 0;
        BYTE* data = nullptr;
        LONG pitch = 0;
        s->GetBufferCount(&parts);
        HRESULT hr = parts == 1 ? s->GetBufferByIndex(0, buffer.out()) : s->ConvertToContiguousBuffer(buffer.out());
        if (FAILED(hr)) return hr;
        if (SUCCEEDED(buffer->QueryInterface(k2DBuffer, reinterpret_cast<void**>(rows.out()))) && SUCCEEDED(rows->Lock2D(&data, &pitch))) {
            hr = send(data, pitch, at);
            rows->Unlock2D();
            return hr;
        }
        DWORD bytes = 0;
        hr = buffer->Lock(&data, nullptr, &bytes);
        if (FAILED(hr)) return hr;
        const UINT64 lines = height_ * 3 / 2;
        // Rows with gaps have no gap behind the last one, or have it.
        if (bytes >= pitch_ * (lines - 1) + width_) hr = send(data, pitch_, at);
        else hr = bytes >= width_ * lines ? send(data, LONG(width_), at) : MF_E_BUFFERTOOSMALL;
        buffer->Unlock();
        return hr;
    }
    HRESULT send(const BYTE* data, LONG pitch, LONGLONG at) { return phone_.shoot({UINT64(ULONG_PTR(data)), UINT64(at), pitch, key_}); }

    // The ring with the pieces.
    void read(UINT64 at, void* to, UINT32 n) const {
        const BYTE* ring = reinterpret_cast<const BYTE*>(seat_) + video::kRingAt;
        const UINT32 begin = UINT32(at % video::kRing), first = n < video::kRing - begin ? n : video::kRing - begin;
        memcpy(to, ring + begin, first);
        memcpy(static_cast<BYTE*>(to) + first, ring, n - first);
    }
    bool next(Piece& p) const {
        const UINT64 there = seat_->given.load(std::memory_order_acquire) - taken_;
        if (!there) return false;
        read(taken_, &p, sizeof p);
        return p.bytes <= there;
    }
    void pass(const Piece& p) { phone_.take(taken_ += (sizeof p + UINT64(p.bytes) + 7) & ~UINT64(7)); }

    HRESULT give(const Piece& p, MFT_OUTPUT_DATA_BUFFER& o) const {
        const bool key = p.kind == Kind::Key;
        const UINT32 before = key ? head_bytes_ : 0, bytes = before + p.bytes;  // so that whoever begins at this one can
        Ref<IMFSample> sample;
        Ref<IMFMediaBuffer> buffer;
        HRESULT hr = S_OK;
        if (o.pSample) {
            sample.hold(o.pSample);
            hr = sample->GetBufferByIndex(0, buffer.out());
        } else {
            hr = MFCreateSample(sample.out());
            if (SUCCEEDED(hr)) hr = MFCreateMemoryBuffer(bytes, buffer.out());
            if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.get());
        }
        BYTE* to = nullptr;
        DWORD room = 0;
        if (SUCCEEDED(hr)) hr = buffer->Lock(&to, &room, nullptr);
        if (FAILED(hr)) return hr;
        if (room >= bytes) memcpy(to, head_, before), read(taken_ + sizeof p, to + before, p.bytes);
        buffer->Unlock();
        if (room < bytes) return MF_E_BUFFERTOOSMALL;
        buffer->SetCurrentLength(bytes);
        const Time t = times_.of(LONGLONG(p.time), usual_);
        sample->SetSampleTime(t.at);
        sample->SetSampleDuration(t.lasts);
        sample->SetUINT32(MFSampleExtension_CleanPoint, key);
        if (!o.pSample) (o.pSample = sample.get())->AddRef();
        return S_OK;
    }

    LONG references_ = 1;
    SRWLOCK lock_ = SRWLOCK_INIT;
    Ref<IMFAttributes> attributes_;
    Ref<IMFMediaType> in_, out_;
    UINT32 width_ = 0, height_ = 0;
    INT32 pitch_ = 0;                        // of pictures that do not say it themselves
    Order order_ = {};
    UINT32 gap_ = 0, bits_ = 0;              // as set; 0: not
    Phone phone_;
    const Seat* seat_ = nullptr;
    UINT32 film_ = 0, epoch_ = 0;
    UINT64 taken_ = 0;                       // bytes of the ring
    BYTE* head_ = nullptr;                   // the parameter sets
    UINT32 head_bytes_ = 0;
    bool key_ = false;                       // the next picture is to be one to begin at
    bool draining_ = false, ended_ = false;  // the rest is wanted; the phone knows
    Times times_;
    Time last_ = {};
    LONGLONG usual_ = 333333;                // how long a picture is to be seen if it does not say it
};

}  // namespace

IUnknown* make_encoder() {
    auto* e = new Encoder;
    if (SUCCEEDED(e->init())) return static_cast<IMFTransform*>(e);
    e->Release();
    return nullptr;
}
