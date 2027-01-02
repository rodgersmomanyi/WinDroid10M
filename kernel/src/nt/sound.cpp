// The session's sound: a device that Windows' audio service finds, and behind it the memory in which our endpoint plugin
// (driver/speaker, in audiodg.exe) and the one who plays its frames meet (driver/common/sound.hpp).
#include "sound.hpp"

#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>

#include "../../driver/common/sound.hpp"
#include "../deaths.hpp"
#include "../fs.hpp"
#include "../log.hpp"
#include "../registry.hpp"
#include "../vm.hpp"
#include "../win32k/session.hpp"
#include "../win32k/window.hpp"
#include "devices.hpp"

namespace pn {
namespace {

using sound::Frame, sound::Shared;

Shared* shared() {
    static Shared* s = [] {
        void* p = mmap(nullptr, sound::kSize, PROT_READ | PROT_WRITE, MAP_SHARED, win32k::kSoundFd, 0);
        return p == MAP_FAILED ? nullptr : static_cast<Shared*>(p);
    }();
    return s;
}

void wake(Shared* s) { syscall(SYS_futex, reinterpret_cast<u32*>(&s->turn), FUTEX_WAKE, 0x7FFFFFFF, nullptr, nullptr, 0); }

// Who played has ended without a word: the reader is not to wait for more.
void silence(const Death& d) {
    Shared* s = shared();
    u32 pid = d.pid;
    if (!s || !pid || !s->running.compare_exchange_strong(pid, 0)) return;
    s->turn.fetch_add(1);
    wake(s);
    win32k::display().ev.notify_all();
    PN_INFO("[sound] process %u played, and has ended", d.pid);
}

// POCKETNT_SOUND=FILE, for tests: what is played goes into that file, 16 bits, stereo, 48000 Hz, and without a head, at
// the pace of a loudspeaker. Here is the reader of the memory that the app is otherwise.
void write_down(const char* path) {
    Shared* s = shared();
    FILE* f = std::fopen(path, "wb");
    if (!s || !f) {
        PN_REFUSED("[sound] nothing can be written to %s", path);
        return;
    }
    auto now = [] {
        timespec t;
        clock_gettime(CLOCK_BOOTTIME, &t);
        return t.tv_sec * 1000000000ull + t.tv_nsec;
    };
    timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    u64 frames = 0, quiet = sound::kRate;  // in the file; without a sound at its end
    for (bool reads = false;;) {
        const u32 turn = s->turn;
        if (!s->running) {
            if (reads) s->reader = 0, reads = false, std::fflush(f);
            syscall(SYS_futex, reinterpret_cast<u32*>(&s->turn), FUTEX_WAIT, turn, nullptr, nullptr, 0);
            clock_gettime(CLOCK_MONOTONIC, &next);
            continue;
        }
        if (!reads || !s->reader) s->read_at = now(), s->reader = 1, reads = true;
        next.tv_nsec += 10'000'000;
        if (next.tv_nsec >= 1'000'000'000) next.tv_nsec -= 1'000'000'000, ++next.tv_sec;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        const sound::Piece p = sound::piece(s, sound::kRate / 100);
        for (u32 i = 0; i < p.frames;) {
            const u32 at = (p.at + i) % sound::kFrames, n = std::min(p.frames - i, sound::kFrames - at);
            const Frame* from = sound::ring(s) + at;
            std::fwrite(from, sizeof(Frame), n, f);
            for (u32 j = 0; j < n; ++j, ++frames) {
                if (!from[j].left && !from[j].right) {
                    ++quiet;
                    continue;
                }
                // Tests take the way through Windows from this: when the sound reaches the loudspeaker.
                if (std::exchange(quiet, 0) >= sound::kRate / 10) {
                    const u64 t = now() / 1000;
                    PN_INFO("[sound] frame %llu of the file is one with sound, taken out at %llu.%06llu s", (unsigned long long)frames,
                            (unsigned long long)(t / 1000000), (unsigned long long)(t % 1000000));
                }
            }
            i += n;
        }
        if (p.frames < sound::kRate / 100) s->missing.fetch_add(sound::kRate / 100 - p.frames);
        s->read = p.at + p.frames;
        s->read_at = now();
    }
}

// Where Audiosrv keeps the volume of what programs play, as a part of the full amplitude in 32 bits, and writes it with
// each step of a volume key. Ringing and notifications have a value of their own (SystemVolume).
constexpr char16_t kVolumes[] = u"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio\\VolumeSettings\\Speaker";
constexpr char16_t kVolume[] = u"MediaPlusVolume";

}  // namespace

void value_was_set(const RegNode& key, const std::u16string& name, u32 type, const void* data, size_t size) {
    if (name.size() != std::size(kVolume) - 1 || upcase(name) != upcase(kVolume) || type != reg::REG_DWORD || size != 4 || !shared()) return;
    if (upcase(reg_path(key)) != upcase(kVolumes)) return;
    u32 v;
    std::memcpy(&v, data, 4);
    shared()->full = v == 0xFFFFFFFF;
}

bool volume_is_full() { return shared() && shared()->full; }

void sound_host_init() {
    on_death(silence);
    if (const char* path = std::getenv("POCKETNT_SOUND")) std::thread(write_down, path).detach();
}

bool sound_plays() { return shared() && shared()->running; }

NTSTATUS sound_ioctl(u32 code, u64 out, u32 out_len, u64& info) {
    if (!shared()) return st::NO_MEMORY;
    if (!devices::may_change_devices("the memory for sound")) return st::ACCESS_DENIED;
    if (code == sound::kTurn) {
        wake(shared());
        win32k::display().ev.notify_all();  // the host tells the app
        return st::SUCCESS;
    }
    if (code != sound::kMap) return st::INVALID_DEVICE_REQUEST;
    if (out_len < 8) return st::BUFFER_TOO_SMALL;
    u64 base = 0;
    const NTSTATUS s = AddressSpace::get().map_view(base, sound::kSize, MEM_MAPPED, PAGE_READWRITE, win32k::kSoundFd, 0, true, nullptr);
    if (!nt_success(s)) return s;
    *gp<u64>(out) = base;
    info = 8;
    return st::SUCCESS;
}

bool speaker_is_on_the_drive() { return access(path_on_c(u"\\Windows\\System32\\" + std::u16string(speaker::kFile)).c_str(), F_OK) == 0; }

static void announce_saved_endpoints(const std::u16string& name, bool records);

// What a computer has that brings its own endpoint: a device with an interface of the class
// DEVINTERFACE_AUDIOENDPOINTPLUGIN, and in its properties the class of the plugin, the direction, and the format it
// starts with. Windows makes the endpoint "Speakers" from that. The one for recording: nt/microphone.cpp.
void announce_endpoint_plugin(const std::u16string& id, const devices::Guid& plugin, bool records) {
    using namespace devices;
    constexpr Guid kPluginInterface = guid("9f2f7b66-65ac-4fa6-8ae4-123c78b89313");
    constexpr Guid kPluginSet = guid("12d83bd7-cf12-46be-8540-812710d3021c");
    constexpr Key kFactory = {kPluginSet, 1}, kDirection = {kPluginSet, 2};
    constexpr Key kFormat = {guid("f19f064d-082c-4e27-bc73-6882a1bb8e4c"), 0};
    constexpr Key kFriendlyName = {guid("a45c254e-df1c-4efd-8020-67d146a850e0"), 14};
    constexpr u32 kTypeBinary = 0x1003;
    struct [[gnu::packed]] {  // WAVEFORMATEXTENSIBLE
        u16 tag = 0xFFFE, channels = 2;
        u32 rate = sound::kRate, bytes_per_second = sound::kRate * 4;
        u16 block = 4, bits = 16, more = 22, valid_bits = 16;
        u32 speakers = 3;
        u8 kind[16] = {1, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71};  // PCM
    } format;
    static_assert(sizeof format == 40);
    const u8* bytes = reinterpret_cast<const u8*>(&format);
    const std::u16string name = u"Phone";
    std::vector<u8> chars(name.size() * 2 + 2);
    std::memcpy(chars.data(), name.data(), name.size() * 2);
    announce(id, {}, kPluginInterface, u"",
                   {{kFriendlyName, kTypeString, chars}, {kFactory, kTypeGuid, {plugin.b, plugin.b + 16}}, {kDirection, kTypeUint32, {records, 0, 0, 0}},
                    {kFormat, kTypeBinary, {bytes, bytes + sizeof format}}}, true);
    announce_saved_endpoints(name, records);
}

// Not before the image's apps are installed: the audio service and its processes come only when there is a device, and
// the first start has the most processes as it is.
void sound_init() {
    if (!speaker_is_on_the_drive()) return;
    if (!apps_are_installed()) {
        PN_INFO("[sound] no sound in this start: the image's apps are still to be installed");
        return;
    }
    announce_endpoint_plugin(u"ROOT\\PNTSPEAKER\\0000", devices::guid("5b6c2f5e-2c1b-4e0b-9c5a-7b1d9e1f4a10"), false);
    {
        RegistryLock lk;
        std::shared_ptr<RegNode> key;  // not there before the volume was changed for the first time
        if (nt_success(reg_open(kVolumes, false, key))) {
            reg_load(*key);
            for (const RegValue& v : key->values) value_was_set(*key, v.name, v.type, v.data.data(), v.data.size());
        }
    }
    PN_INFO("[sound] there is a sound device");
}

// Re-announce persisted SWD\MMDEVAPI endpoints from the registry. AudioEndpointBuilder only calls SwDeviceCreate on
// first-ever creation, while MMDevices\Audio\{Render,Capture}\* persists across reboots; without this,
// PhoneAudioSes / MMDevAPI / XAudio2 fail with ERROR_NOT_FOUND (0x80070490) on subsequent sessions.
static void announce_saved_endpoints(const std::u16string& name, bool records) {
    using namespace devices;
    // announce() leaves owner == 0, so if AudioEndpointBuilder later calls SwDeviceCreate for the same id,
    // devices::create() and register_interface() adopt and update the existing objects without collision.
    // GUIDs/PIDs below are standard Windows SDK (mmdeviceapi.h / devpkey.h) keys, verified in AudioEndpointBuilder.dll.
    constexpr Guid kAudioRenderInterface = guid("e6327cad-dcec-4949-ae8a-991e976a79d2");  // DEVINTERFACE_AUDIO_RENDER
    constexpr Guid kAudioCaptureInterface = guid("2eef81be-33fa-4800-9670-1cd474972c3f");  // DEVINTERFACE_AUDIO_CAPTURE
    constexpr Key kFriendlyName = {guid("a45c254e-df1c-4efd-8020-67d146a850e0"), 14};      // DEVPKEY_Device_FriendlyName
    constexpr Key kDeviceDesc = {guid("a45c254e-df1c-4efd-8020-67d146a850e0"), 2};        // DEVPKEY_Device_DeviceDesc
    constexpr Key kIfFriendlyName = {guid("026e516e-b814-414b-83cd-856d6fef4822"), 2};    // DEVPKEY_DeviceInterface_FriendlyName
    constexpr Key kEndpointId = {guid("9c119480-ddc2-4954-a150-5bd240d454ad"), 0};        // PKEY_AudioEndpoint_Id
    constexpr Key kFormFactor = {guid("1da5d803-d492-4edd-8c23-e0c0ffee7f0e"), 0};        // PKEY_AudioEndpoint_FormFactor
    constexpr Key kIconPath = {guid("259abffc-50a7-47ce-af08-68c9a7d73366"), 12};         // PKEY_DeviceClass_IconPath
    constexpr Key kInLocalMachine = {guid("78c34fc8-104a-4aca-9ea4-524d52996e57"), 90};   // PKEY_Devices_InLocalMachineContainer
    constexpr Key kGenericDriverInstalled = {guid("a8b865dd-2e3d-4094-ad97-e593a70c75d6"), 17};  // DEVPKEY_Device_GenericDriverInstalled
    auto str_bytes = [](const std::u16string& s) {
        std::vector<u8> v(s.size() * 2 + 2, 0);
        std::memcpy(v.data(), s.data(), s.size() * 2);
        return v;
    };
    auto read_reg_str = [](const RegValue* v) -> std::u16string {
        if (!v || v->data.size() < 2) return {};
        std::u16string s(v->data.size() / 2, 0);
        std::memcpy(s.data(), v->data.data(), s.size() * 2);
        while (!s.empty() && s.back() == 0) s.pop_back();
        return s;
    };
    const std::vector<u8> dev_true = {0xFF};
    struct SavedEndpoint {
        std::u16string dev_id, ep_id, desc, adapter, icon;
        u32 form_factor = 1;
    };
    std::vector<SavedEndpoint> saved;
    {
        RegistryLock lk;
        std::shared_ptr<RegNode> all;
        const std::u16string key = u"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\";
        if (nt_success(reg_open(key + (records ? u"Capture" : u"Render"), false, all))) {
            reg_load(*all);
            for (const auto& k : all->kids) {
                if (k->deleted) continue;
                reg_load(*k);
                if (const RegValue* ds = reg_value(*k, u"DeviceState"); ds && ds->type == reg::REG_DWORD && ds->data.size() >= 4) {
                    u32 state = 0;
                    std::memcpy(&state, ds->data.data(), 4);
                    if (state == 2) continue;  // skip explicitly disabled (DEVICE_STATE_DISABLED) endpoints
                }
                RegNode* props = reg_child(*k, u"Properties");
                if (!props) continue;
                reg_load(*props);
                const std::u16string dev_id = read_reg_str(reg_value(*props, u"{9c119480-ddc2-4954-a150-5bd240d454ad},2"));
                if (dev_id.empty() || upcase(dev_id).find(u"SWD\\MMDEVAPI\\") != 0) continue;
                SavedEndpoint r;
                r.dev_id = dev_id;
                r.ep_id = dev_id.substr(std::size(u"SWD\\MMDEVAPI\\") - 1);
                r.desc = read_reg_str(reg_value(*props, u"{a45c254e-df1c-4efd-8020-67d146a850e0},2"));
                if (r.desc.empty()) r.desc = records ? u"Microphone" : u"Speakers";
                r.adapter = read_reg_str(reg_value(*props, u"{b3f8fa53-0004-438e-9003-51a46e139bfc},6"));
                if (r.adapter.empty()) r.adapter = name;
                r.icon = read_reg_str(reg_value(*props, u"{259abffc-50a7-47ce-af08-68c9a7d73366},12"));
                if (r.icon.empty()) r.icon = u"%windir%\\system32\\mmres.dll,-3010";
                if (const RegValue* ff = reg_value(*props, u"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0"); ff && ff->data.size() >= 4)
                    std::memcpy(&r.form_factor, ff->data.data(), 4);
                saved.push_back(std::move(r));
            }
        }
    }
    for (const SavedEndpoint& r : saved) {
        const std::vector<u8> r_name = str_bytes(r.desc + u" (" + r.adapter + u")");
        const std::vector<u8> r_desc = str_bytes(r.desc);
        const std::vector<u8> r_ep = str_bytes(r.ep_id);
        const std::vector<u8> r_icon = str_bytes(r.icon);
        std::vector<u8> r_ff(4);
        std::memcpy(r_ff.data(), &r.form_factor, 4);
        announce(r.dev_id,
                 {{kFriendlyName, kTypeString, r_name}, {kDeviceDesc, kTypeString, r_desc},
                  {kIconPath, kTypeString, r_icon}, {kInLocalMachine, kTypeBoolean, dev_true},
                  {kGenericDriverInstalled, kTypeBoolean, dev_true}, {kFormFactor, kTypeUint32, r_ff},
                  {kEndpointId, kTypeString, r_ep}},
                 records ? kAudioCaptureInterface : kAudioRenderInterface, u"",
                 {{kFriendlyName, kTypeString, r_name}, {kIfFriendlyName, kTypeString, r_name},
                  {kDeviceDesc, kTypeString, r_desc}, {kIconPath, kTypeString, r_icon},
                  {kInLocalMachine, kTypeBoolean, dev_true}, {kGenericDriverInstalled, kTypeBoolean, dev_true},
                  {kFormFactor, kTypeUint32, r_ff}, {kEndpointId, kTypeString, r_ep}},
                 false);
    }
}

}  // namespace pn
