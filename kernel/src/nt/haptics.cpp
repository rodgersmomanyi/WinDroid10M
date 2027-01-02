// The phone's vibration motor. None of this is documented; it is how the programs of 10.0.15254 use it [read from code].
// They look for the interface class below, open the device for reading and writing, and send one request, whose 48 bytes
// are the same from 32-bit programs:
//
//   00  48, the size        10  2
//   04  1                   14  the strength in percent
//   08  1                   18  zeros
//   0C  0                   2C  1: the motor is to run, 0: it is to stop
//
// None of them says how long: whoever wants 300 ms sends a 1, keeps the time itself, and sends a 0. ShellChrome.dll does so
// for the navigation bar (+16e1d0), eventsnd.dll for ringing and notifications (+ed38), Windows.Phone.Devices.dll (+132b0) and
// Windows.Devices.Haptics.dll (+153d0) for apps; AudioSes, MobileUI, PlatformInterop and UIXAvatar have the same request.
#include "haptics.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>

#include "../boot.hpp"
#include "../deaths.hpp"
#include "../log.hpp"
#include "../registry.hpp"
#include "../vm.hpp"
#include "../win32k/window.hpp"
#include "devices.hpp"

namespace pn {
namespace {

constexpr devices::Guid kInterface = devices::guid("825e8fd3-6467-4a5b-abfb-bb010734ff4d");
constexpr u32 kSwitch = 0x228000;

struct Request {
    u32 size, one, another, zero, two, strength, zeros[5], on;
};
static_assert(sizeof(Request) == 48);

// The motor, in one word of the session's memory: who changes it and who looks sees all of it at once, without a lock.
// There is one motor for all. Who has started it last can stop it: after a touch of the navigation bar the shell stops it,
// and must not end what an app has begun meanwhile.
struct Motor {
    u32 pid = 0;
    u16 starts = 0;  // counts up, so that one which is over before the host looks is noticed all the same
    u8 strength = 0;
    u8 runs = 0;
};
static_assert(sizeof(Motor) == sizeof(u64));

// change() says whether it is to be another.
template <typename Change>
void turn(Change&& change) {
    std::atomic<u64>& word = win32k::display().motor;
    for (u64 before = word;;) {
        Motor m = std::bit_cast<Motor>(before);
        if (!change(m)) return;
        if (word.compare_exchange_weak(before, std::bit_cast<u64>(m))) break;
    }
    win32k::display().ev.notify_all();
}

void stop(u32 pid) {
    turn([&](Motor& m) { return m.runs && m.pid == pid && (m.runs = 0, true); });
}

// What the kernel keeps for a handle: the start that was made with it. When it is closed, the motor does not go on; what
// another handle has started since does.
struct Handle {
    std::atomic<u64> mine{0};
    ~Handle() {
        if (mine) turn([&](Motor& m) { return m.runs && std::bit_cast<u64>(m) == mine && (m.runs = 0, true); });
    }
};
std::shared_ptr<Handle> of(File& f) {
    static std::mutex mu;
    std::lock_guard lk(mu);
    if (!f.state) f.state = std::make_shared<Handle>();  // also for a handle that was inherited
    return std::static_pointer_cast<Handle>(f.state);
}

// A phone's maker says there whether the navigation bar vibrates when it is touched, how strongly, and for how many ms; the
// image has only the empty key. ShellChrome.dll reads it when it starts (+16de1c), and Settings changes "Vibrate"
// (HapticHandler.dll). What is there stays.
void set_defaults() {
    static constexpr struct { const char16_t* name; u32 value; } kDefaults[] = {{u"Vibrate", 1}, {u"Intensity", 80}, {u"Duration", 35}};
    RegistryLock lk;
    std::shared_ptr<RegNode> key;
    bool made;
    for (const char16_t* path : {u"\\REGISTRY\\MACHINE\\SYSTEM\\TOUCH", u"\\REGISTRY\\MACHINE\\SYSTEM\\TOUCH\\BUTTONS"})
        if (!nt_success(reg_create(path, 0, u"", key, made))) return;
    reg_load(*key);
    for (const auto& [name, value] : kDefaults)
        if (!reg_value(*key, name)) reg_set_value(*key, name, reg::REG_DWORD, reinterpret_cast<const u8*>(&value), sizeof value);
}

}  // namespace

void haptics_init() {
    if (const char* motor = std::getenv("POCKETNT_MOTOR"); motor && *motor == '0') {
        PN_INFO("[haptics] the phone has no motor");
        return;
    }
    set_defaults();
    constexpr devices::Key kFriendlyName = {devices::guid("a45c254e-df1c-4efd-8020-67d146a850e0"), 14};
    constexpr char16_t kName[] = u"Vibration";
    const u8* bytes = reinterpret_cast<const u8*>(kName);
    const devices::Property name = {kFriendlyName, devices::kTypeString, {bytes, bytes + sizeof kName}};
    devices::announce(u"ROOT\\PNTVIB\\0000", {name}, kInterface, u"", {name});
}

std::shared_ptr<File> haptics_open(const std::u16string& device) {
    if (device != u"PNTVIB" || !devices::exists(devices::Kind::Device, u"ROOT\\PNTVIB\\0000")) return nullptr;
    return make_fd_file(-1, false, Device::Haptics);
}

NTSTATUS haptics_ioctl(File& f, u32 code, u64 in, u32 in_len) {
    if (code != kSwitch) {
        PN_REFUSED("[haptics] request 0x%x is not known", code);
        return st::INVALID_DEVICE_REQUEST;
    }
    Request r;
    if (in_len < sizeof r) return st::BUFFER_TOO_SMALL;
    if (!AddressSpace::get().readable(in, sizeof r)) return st::ACCESS_VIOLATION;
    std::memcpy(&r, gp<void>(in), sizeof r);
    if (r.size != sizeof r || r.one != 1 || r.another != 1 || r.two != 2 || r.on > 1) {
        PN_REFUSED("[haptics] a request of another kind: %u %u %u %u %u %u, %u", r.size, r.one, r.another, r.zero, r.two, r.strength, r.on);
        return st::INVALID_PARAMETER;
    }
    const u32 pid = static_cast<u32>(process().pid);
    const u8 strength = static_cast<u8>(std::min(r.strength, 100u));
    PN_TRACE("    motor: %s, %u percent", r.on ? "on" : "off", strength);
    if (!r.on || !strength) stop(pid);
    else turn([&, handle = of(f)](Motor& m) {
        m = {pid, static_cast<u16>(m.starts + 1), strength, 1};
        handle->mine = std::bit_cast<u64>(m);
        return true;
    });
    return st::SUCCESS;
}

void haptics_host_init() {
    on_death([](const Death& d) { stop(d.pid); });
}

bool haptics_news(MotorTold& told, std::string& line) {
    const Motor m = std::bit_cast<Motor>(win32k::display().motor.load());
    if (!std::exchange(told.any, true)) told.starts = static_cast<u16>(m.starts - m.runs);  // what is over is no news for a display that comes now
    if (told.starts != m.starts) {
        told.starts = m.starts;
        told.runs = true;
        line = "V " + std::to_string(m.strength);
        return true;
    }
    if (!told.runs || m.runs) return false;
    told.runs = false;
    line = "V 0";
    return true;
}

}  // namespace pn
