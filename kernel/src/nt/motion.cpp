// Foreground Mobile sensors. WinRT asks for an interface of the sensor's type, both from
// SensorService and from ordinary apps. Settings and pending reads belong to each open file.
// Only the latest hardware sample and current demand are shared. See docs/sensors.md.
#include "motion.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "../boot.hpp"
#include "../deaths.hpp"
#include "../win32k/window.hpp"
#include "afd.hpp"
#include "devices.hpp"

namespace pn {
namespace {
using namespace devices;
using win32k::UserGuard;

// WDK SensorsDef.h, in PhoneSensors.kt order. Only hardware Android reports is announced.
constexpr Guid kProps = guid("d4247382-969d-4f24-bb14-fb9671870bbf");
constexpr Guid kData = guid("c458f8a7-4ae8-4777-9607-2e9bdd65110a");
constexpr Guid kMotion = guid("cd09daf1-3b2e-4c3d-b598-b5e5ff93fd46");
constexpr Guid kOrientation = guid("9e6c04b6-96fe-4954-b726-68682a473f69");
constexpr Guid kAmbient = guid("17a665c0-9063-4216-b202-5c7a255e18ce");
constexpr Guid kEnvironment = guid("323439aa-7f66-492b-ba0c-73e9aa0a65d5");
constexpr float kDegrees = 57.2957795f, kG = -1.f/9.80665f;
enum Which : u32 { Accel, Gyro, Magnetic, Rotation, Light, Barometer, Proximity, Linear, Gravity, Count };
struct KindInfo {
    Guid type, category;
    const char16_t* name;
    u32 first, count;  // PKEY_SensorData field ids, not including the timestamp
    float scale, threshold;
};
constexpr KindInfo kKinds[Count] = {
    {guid("c2fb0f5f-e2d2-4c78-bcd0-352a9582819d"), kMotion, u"Accelerometer", 10, 3, kG, 0.1f},
    {guid("09485f5a-759e-42c2-bd4b-a349b75c8643"), kMotion, u"Gyrometer", 40, 3, kDegrees, 0.1f},
    {guid("55e5effb-15c7-40df-8698-a84b7c863c53"), kOrientation, u"Magnetometer", 20, 4, 1.f, 0.1f},
    {guid("cdb5d8f7-3cfd-41c8-8542-cce622cf5d6e"), kOrientation, u"Orientation", 70, 4, 1.f, 10.f},
    {guid("97f115c8-599a-4153-8894-d2d12899918a"), kAmbient, u"Ambient light", 60, 1, 1.f, 0.25f},
    {guid("0e903829-ff8a-4a93-97df-3dcbde402288"), kEnvironment, u"Barometer", 100, 1, 0.001f, 0.0001f},
    {guid("5220dae9-3179-4430-9f90-06266d2a34de"), kMotion, u"Proximity", 90, 2, 10.f, 0.f},
    // Standalone linear and gravity sensors use the accelerometer fields. Keys 75..77
    // are optional additional fields of the fused rotation sensor.
    {guid("038b0283-97b4-41c8-bc24-5ff1aa48fec7"), kMotion, u"Linear acceleration", 10, 3, kG, 0.01f},
    {guid("03b52c73-bb76-463f-9524-38de76eb700b"), kMotion, u"Gravity", 10, 3, kG, 0.01f},
};
struct Hardware {
    float range = 0, resolution = 0;
    u32 minimum = 0;
};
struct Measurement {
    u64 time = 0, serial = 0;
    i32 accuracy = 0;
    u32 session = 0;
    float v[4] = {};
};
struct Request {
    u32 pid = 0, sensor = 0, interval = 0;
};
struct Motion {
    win32k::ShmEvent changed;
    bool enabled = false, revoked = false;
    u32 generation = 0;
    u32 session = 0;
    u64 serial = 0;
    Hardware hardware[Count];
    Measurement latest[Count];
    Request requests[64];
    u32 periods[Count] = {};
};
Motion& state() { return win32k::shared_state<Motion>(win32k::SLOT_MOTION); }

// Under the user lock. Recompute on start, stop, interval change, close and process death.
void recompute(Motion& m) {
    u32 periods[Count] = {};
    for (const auto& r : m.requests) if (r.pid && r.interval) {
        u32& fastest = periods[r.sensor];
        if (!fastest || r.interval < fastest) fastest = r.interval;
    }
    if (std::equal(std::begin(periods), std::end(periods), m.periods)) return;
    for (u32 i = 0; i < Count; ++i) {
        if (!periods[i]) m.latest[i] = {};
        m.periods[i] = periods[i];
    }
    ++m.generation;
    win32k::display().ev.notify_all();
}

void process_ended(const Death& d) {
    if (!win32k::session_has(win32k::SLOT_MOTION)) return;
    UserGuard g;
    auto& m = state();
    for (auto& r : m.requests) if (r.pid == d.pid) r = {};
    recompute(m);
}

std::u16string instance(u32 i) { return u"ROOT\\PNTMOTION\\000" + std::u16string(1, char16_t(u'0' + i)); }
std::u16string path(u32 i) {
    auto p = instance(i);
    std::replace(p.begin(), p.end(), u'\\', u'#');
    return upcase(p + u'#' + widen(to_text(kKinds[i].type)) + u"\\0");
}
void announce_sensor(u32 i) {
    constexpr Guid device = guid("a45c254e-df1c-4efd-8020-67d146a850e0");
    constexpr Guid names = guid("026e516e-b814-414b-83cd-856d6fef4822");
    auto id = [](Key key, Guid v) { return Property{key, kTypeGuid, {v.b, v.b + 16}}; };
    auto text = [](Key key, const std::u16string& v) {
        Property p{key, kTypeString, std::vector<u8>((v.size() + 1)*2)};
        std::memcpy(p.data.data(), v.data(), v.size()*2);
        return p;
    };
    auto number = [](u32 key, u32 type, u32 v) {
        Property p{{kProps, key}, type, std::vector<u8>(4)};
        std::memcpy(p.data.data(), &v, 4);
        return p;
    };
    const auto& k = kKinds[i];
    const std::u16string name = u"Android " + std::u16string(k.name);
    // Stable local class ids, independent of the hardware serial number.
    Guid sensor = guid("3b54c9e1-b5a8-4120-9e1e-23e5d96de301");
    sensor.b[15] += static_cast<u8>(i);
    std::vector<Property> props = {text({names,2}, name), id({kProps,2}, k.type), id({kProps,3}, k.category),
        number(4, kTypeUint32, 0), {{kProps,5}, kTypeBoolean, {0xff}}, text({kProps,6}, name),
        text({kProps,7}, u"WinDroid"), text({kProps,8}, k.name), id({kProps,9}, sensor),
        number(24, kTypeUint32, 0)};
    if (i == Proximity) props.push_back(number(80, kTypeUint32, 0));
    devices::announce(instance(i), {text({device, 2}, name), text({device, 14}, name), text({device, 9}, u"Sensor"),
        id({device, 10}, guid("5175d334-c371-4806-b3ba-71fd53c9258d"))}, k.type, u"0", props);
}

template <size_t N> bool fields(std::string_view line, i32 (&values)[N]) {
    for (auto& value : values) {
        if (line.empty() || line.front() != ' ') return false;
        line.remove_prefix(1);
        auto got = std::from_chars(line.data(), line.data() + line.size(), value);
        if (got.ec != std::errc{}) return false;
        line.remove_prefix(got.ptr - line.data());
    }
    return line.empty();
}

void inventory(std::string_view line) {
    i32 data[3 * Count];
    if (!fields(line, data)) return;
    Hardware all[Count];
    for (u32 i = 0; i < Count; ++i) {
        const auto* a = data + i * 3;
        if (a[2] < 0) continue;
        const auto range = std::bit_cast<float>(a[0]), resolution = std::bit_cast<float>(a[1]);
        if (!std::isfinite(range) || !std::isfinite(resolution) || range <= 0 || resolution < 0) continue;
        all[i] = {range, resolution, std::clamp<u32>((u32(a[2])+999)/1000, 20, 10000)};
    }
    {
        UserGuard g;
        auto& m = state();
        if (m.enabled || m.revoked) return;
        m.enabled = true;
        std::copy_n(all, Count, m.hardware);
    }
    for (u32 i = 0; i < Count; ++i) if (all[i].minimum) announce_sensor(i);
}

// Only processes with a pending sensor read need to wake on motion.
void wake_on_sample() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::thread([] {
            auto& event = state().changed;
            for (u32 seq = event.seq;;) {
                event.wait(seq, 3'600'000);
                seq = event.seq;
                retry_io();
            }
        }).detach();
    });
}

// SENSOR_COLLECTION_LIST is an NDR stream of PROPERTYKEYs, variant types and referents,
// then their values. Verified with the public CollectionsListSerializeToBuffer helper.
constexpr u32 kFloat = 4, kBool = 11, kNumber = 19, kFileTime = 64, kId = 72;
struct Value { u32 key, type; u64 data; };
using Values = std::vector<Value>;
using Words = std::vector<u32>;
Value real(u32 key, float v) { return {key, kFloat, std::bit_cast<u32>(v)}; }
void add(Words& b, const Guid& g) {
    const auto at = b.size();
    b.resize(at + 4);
    std::memcpy(&b[at], g.b, 16);
}
Words collection(u32 which, const Guid& set, const Values& values) {
    const u32 n = static_cast<u32>(values.size());
    Words b = {0x81001, 0xCCCCCCCC, 0, 0, 0x20000, n, 0x20004, n};
    auto bytes = [](u32 type) -> u32 { return type == kId ? 16 : type == kFileTime ? 8 : type == kBool ? 2 : 4; };
    u32 id = 0x20008;
    for (const auto& v : values) {
        add(b, set);
        b.insert(b.end(), {v.key, v.type, bytes(v.type), id});
        id += 4;
    }
    size_t decoded = 2 + 12*n;
    for (const auto& v : values) {
        b.push_back(bytes(v.type));
        if (v.type == kId) {
            add(b, kKinds[which].type);
            decoded += 4;
        } else {
            b.push_back(static_cast<u32>(v.data));
            if (v.type == kFileTime) b.push_back(static_cast<u32>(v.data >> 32));
        }
    }
    if (b.size() % 2) b.push_back(0);
    b[2] = static_cast<u32>(b.size()*4 - 16);
    // The caller decodes in a buffer of this same size. Padding for 64-bit PROPVARIANT
    // storage and referenced GUIDs does not count towards the NDR payload length.
    b.resize(std::max(decoded, b.size()));
    return b;
}

Values defaults(u32 i) {
    if (i == Rotation) return {real(81, kKinds[i].threshold)};
    if (i == Proximity) return {};
    if (i == Light) return {real(60, kKinds[i].threshold), real(64, 1.f)};
    const auto& k = kKinds[i];
    Values ret;
    for (u32 j = 0; j < std::min(k.count, 3u); ++j) ret.push_back(real(k.first + j, k.threshold));
    return ret;
}

// Only numeric thresholds are writable. Read the supported fields into a fresh local
// collection. Never echo a caller's raw variant, pointer or property to another program.
bool thresholds(Values& values, u64 in, u32 bytes) {
    if (!in || bytes < 32 || bytes > 512 || bytes % 4) return false;
    u32 words[128];
    std::memcpy(words, gp<void>(in), bytes);
    const u32 n = words[5];
    if (words[0] != 0x81001 || n > values.size() || words[7] != n || bytes < 32 + n*40) return false;
    Values next = values;
    for (u32 j = 0; j < n; ++j) {
        const u32* key = words + 8 + j*8;
        const u32* data = words + 8 + n*8 + j*2;
        if (std::memcmp(key, kData.b, 16) || key[5] != kFloat || key[6] != 4 || data[0] != 4) return false;
        auto it = std::find_if(next.begin(), next.end(), [key](const Value& v) { return v.key == key[4]; });
        auto value = std::bit_cast<float>(data[1]);
        if (it == next.end() || !std::isfinite(value) || value < 0) return false;
        it->data = data[1];
    }
    values.swap(next);
    return true;
}

// Compare with each reader's last report, not the last hardware sample. In the WDK
// model zero selects streaming. For rotations q and -q describe the same orientation.
bool changed(u32 i, const Values& limits, const Measurement& last, const Measurement& next) {
    if (!last.serial || last.session != next.session || limits.empty()) return true;
    auto limit = [&](u32 j) { return std::bit_cast<float>(static_cast<u32>(limits[j].data)); };
    if (i == Rotation) {
        if (!limit(0) || last.accuracy != next.accuracy) return true;
        double dot = 0, a = 0, b = 0;
        for (u32 j = 0; j < 4; ++j) {
            const double x = last.v[j], y = next.v[j];
            dot += x*y;
            a += x*x;
            b += y*y;
        }
        if (!a || !b) return false;
        const double cosine = std::min(std::abs(dot) / std::sqrt(a*b), 1.0);
        return 2 * std::acos(cosine) * kDegrees >= limit(0);
    }
    if (i == Light) {
        const auto delta = std::abs(next.v[0] - last.v[0]);
        return delta >= std::max(std::abs(last.v[0]) * limit(0), limit(1));
    }
    for (u32 j = 0; j < limits.size(); ++j)
        if (std::abs((next.v[j] - last.v[j]) * kKinds[i].scale) >= limit(j)) return true;
    return i == Magnetic && last.accuracy != next.accuracy;
}

Values reading(u32 i, const Hardware& h, const Measurement& sample) {
    const auto& k = kKinds[i];
    Values v = {{2, kFileTime, sample.time}};
    if (i == Proximity) {
        // A binary proximity sensor usually reports its full range for "far".
        v.push_back({90, kBool, sample.v[0] < std::min(5.f, h.range) ? 65535u : 0u});
        v.push_back({91, kNumber, static_cast<u32>(std::clamp(sample.v[0]*10, 0.f, 100000.f))});
    } else {
        for (u32 j = 0; j < (i == Magnetic ? 3 : k.count); ++j)
            v.push_back(real(k.first + j, sample.v[j] * k.scale));
        if (i == Magnetic || i == Rotation) v.push_back({23, kNumber, static_cast<u32>(std::clamp(sample.accuracy, 0, 3))});
        // Mobile's Compass needs field 74 even to return a magnetic reading. Match
        // CompassReading.HeadingTrueNorth's documented fallback without location.
        if (i == Rotation) v.push_back(real(74, 0.f));
    }
    return v;
}

struct Sensor {
    std::mutex mu;
    const u32 which;
    const Hardware hw;
    const u32 capacity;
    u32 interval, mode = 0;
    Measurement last;
    Request* active = nullptr;
    Values limits;
    Sensor(u32 i, Hardware h)
        : which(i), hw(h), capacity(static_cast<u32>(collection(i, kData, reading(i, h, {})).size()*4)),
          interval(std::max(40u, h.minimum)), limits(defaults(i)) {}

    bool start() {
        UserGuard g;
        auto& m = state();
        if (!m.enabled) return false;
        if (!active) for (auto& r : m.requests) if (!r.pid) { active = &r; break; }
        if (!active) return false;
        *active = {static_cast<u32>(process().pid), which, interval};
        last = {};
        recompute(m);
        return true;
    }
    void stop() {
        if (!active) return;
        UserGuard g;
        *active = {};
        active = nullptr;
        recompute(state());
    }
    ~Sensor() { stop(); }
};

}  // namespace

void motion_host_init() { on_death(process_ended); }

void motion_line(const std::string& line) {
    const std::string_view s = line;
    if (s.starts_with("M have ")) return inventory(s.substr(6));
    if (!win32k::session_has(win32k::SLOT_MOTION)) return;
    auto& m = state();
    if (s == "M clear" || s == "M off") {
        UserGuard g;
        // Turning sharing back on requires a new Windows session. An old inventory on
        // a reconnect cannot restore access to a sensor, even through an existing handle.
        if (s == "M off") {
            m.enabled = false;
            m.revoked = true;
        }
        ++m.session;
        for (auto& v : m.latest) v = {};
        m.changed.notify_all();
        return;
    }
    i32 data[7];  // index, age in microseconds, accuracy and up to four floats as raw bits
    if (!fields(s.substr(1), data) || u32(data[0]) >= Count || u32(data[1]) > 1'000'000) return;
    const u32 i = data[0];
    Measurement next;
    // SensorManager has a separate "no contact" state. In the WDK enum zero means
    // unknown. Treat Android's unreliable and low states conservatively as unreliable.
    next.accuracy = data[2] < 0 ? 0 : std::clamp(data[2], 1, 3);
    for (u32 j = 0; j < 4; ++j) {
        next.v[j] = std::bit_cast<float>(data[3+j]);
        if (!std::isfinite(next.v[j]) || std::abs(next.v[j]) > 1.0e8f) return;
    }
    next.time = system_time_100ns() - u64(data[1])*10;
    {
        UserGuard g;
        if (!m.enabled || !m.periods[i]) return;
        next.session = m.session;
        next.serial = ++m.serial;
        m.latest[i] = next;
    }
    m.changed.notify_all();
}

// Called under the display host's user lock. Only updates go through the socket.
bool motion_demand(u32& seen, std::string& line) {
    if (!win32k::session_has(win32k::SLOT_MOTION)) return false;
    const auto& m = state();
    if (!m.enabled || seen == m.generation) return false;
    seen = m.generation;
    line = "M";
    for (u32 period : m.periods) line += ' ' + std::to_string(period);
    return true;
}

std::shared_ptr<File> motion_open(const std::u16string& name) {
    if (!win32k::session_has(win32k::SLOT_MOTION)) return nullptr;
    u32 i = 0;
    while (i < Count && name != path(i)) ++i;
    if (i == Count) return nullptr;
    Hardware hw;
    {
        UserGuard g;
        auto& m = state();
        if (!m.enabled || !m.hardware[i].minimum) return nullptr;
        hw = m.hardware[i];
    }
    auto f = make_fd_file(-1, false, Device::Motion);
    f->state = std::make_shared<Sensor>(i, hw);
    attach_endpoint(*f, -1);
    return f;
}

// Codes observed on this Mobile edition, correlated with SensorsNativeApi.V2 exports.
// Queries with a single DWORD first ask for the required buffer size.
NTSTATUS motion_ioctl(Call& c, const std::shared_ptr<File>& f, u32 code, u64 in, u32 in_len, u64 out, u32 out_len) {
    auto& sensor = *std::static_pointer_cast<Sensor>(f->state);
    const u32 i = sensor.which;
    const auto& k = kKinds[i];
    std::unique_lock lk(sensor.mu);
    Words b;
    switch (code) {
        case 0x220004:
            if (!sensor.start()) return st::UNSUCCESSFUL;
            break;
        case 0x220008:
            sensor.stop();
            retry_io();
            break;
        case 0x22000C: {  // SENSOR_PROPERTY_LIST
            const u32 count = 1 + k.count + (i == Rotation ? 2 : 0);
            b = {8 + 20*count, count};
            add(b, kData);
            b.push_back(2);
            for (u32 j = 0; j < k.count; ++j) add(b, kData), b.push_back(k.first + j);
            if (i == Rotation) {
                add(b, kData); b.push_back(23);
                add(b, kData); b.push_back(74);
            }
            break;
        }
        case 0x220010: {
            Values props = {{2, kId, 0}, {20, kNumber, sensor.active ? 2u : 1u},
                            {21, kNumber, sensor.hw.minimum}, {22, kNumber, sensor.capacity}};
            if (i == Rotation) props.push_back({40, kBool, 65535});
            b = collection(i, kProps, props);
            break;
        }
        case 0x220014: {  // resolution and measurement range for one numeric field
            if (!in || in_len < sizeof(Key)) return st::INVALID_PARAMETER;
            Key key;
            std::memcpy(&key, gp<void>(in), sizeof key);
            if (key.set != kData || key.id < k.first || key.id >= k.first + k.count) return st::NOT_FOUND;
            if ((i == Magnetic && key.id == 23) || (i == Proximity && key.id == 90)) return st::NOT_FOUND;
            float max = i == Rotation ? 1.f : sensor.hw.range * std::abs(k.scale);
            float min = i == Light || i == Proximity || i == Barometer ? 0 : -max;
            b = collection(i, kProps, {real(50, sensor.hw.resolution * std::abs(k.scale)), real(51, min), real(52, max)});
            break;
        }
        case 0x220018: b = {sensor.interval}; break;
        case 0x22001C:
            if (!in || in_len != 4) return st::INVALID_PARAMETER;
            sensor.interval = std::clamp<u32>(*gp<u32>(in), sensor.hw.minimum, 10000);
            if (sensor.active && !sensor.start()) return st::UNSUCCESSFUL;
            break;
        case 0x220020: b = collection(i, kData, sensor.limits); break;
        case 0x220024:
            if (!thresholds(sensor.limits, in, in_len)) return st::INVALID_PARAMETER;
            break;
        case 0x220028: {  // The Mobile fusion client waits for an asynchronous completion before Start.
            if (i != Rotation || in_len || out_len) return st::INVALID_DEVICE_REQUEST;
            lk.unlock();
            return submit_io(c, f, 0, [queued = false](NTSTATUS& s, u64& info, NTSTATUS end) mutable {
                if (!queued && !end) { queued = true; return false; }
                info = 0;
                s = end;
                return true;
            });
        }
        case 0x220040: b = {sensor.mode}; break;
        case 0x220044:
            if (!in || in_len != 4 || *gp<u32>(in) > 1) return st::INVALID_PARAMETER;
            sensor.mode = *gp<u32>(in);
            break;
        case 0x220048: b = {0}; break;  // no batching
        case 0x220050: b = collection(i, kData, defaults(i)); break;
        default: return st::INVALID_DEVICE_REQUEST;
    }
    lk.unlock();
    if (out_len == 4 && b.size() > 1) b = {static_cast<u32>(4*b.size())};
    if (out_len < 4*b.size()) return st::BUFFER_TOO_SMALL;
    if (!b.empty()) {
        if (!out) return st::INVALID_PARAMETER;
        std::memcpy(gp<void>(out), b.data(), b.size() * 4);
    }
    complete_io(c, c.arg(1), c.arg(4), st::SUCCESS, b.size() * 4);
    return st::SUCCESS;
}

NTSTATUS motion_read(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len) {
    if (!buf || len < std::static_pointer_cast<Sensor>(f->state)->capacity) return st::BUFFER_TOO_SMALL;
    wake_on_sample();
    return submit_io(c, f, 0, [w = std::weak_ptr<File>(f), buf, len, queued = false](NTSTATUS& s, u64& info, NTSTATUS end) mutable {
        auto file = w.lock();
        if (end || !file) return s = end ? end : 0xC0000120, true;
        auto& sensor = *std::static_pointer_cast<Sensor>(file->state);
        std::lock_guard lk(sensor.mu);
        if (!sensor.active) return s = 0xC0000120, true;
        // Mobile expects an overlapped read to pend even if the current sample is ready.
        if (!queued) { queued = true; return false; }
        Measurement sample;
        {
            UserGuard g;
            auto& m = state();
            if (!m.enabled) return s = 0xC0000120, true;
            sample = m.latest[sensor.which];
        }
        if (!sample.serial || sample.serial == sensor.last.serial) return false;
        // Light and proximity change on events, for which every change matters.
        if (sensor.which != Light && sensor.which != Proximity) {
            if (system_time_100ns() - sample.time > 10'000'000) return false;
            if (sample.session == sensor.last.session && sample.time > sensor.last.time &&
                sample.time - sensor.last.time < sensor.interval*8000ull) return false;
        }
        if (!changed(sensor.which, sensor.limits, sensor.last, sample)) return false;
        sensor.last = sample;
        auto data = collection(sensor.which, kData, reading(sensor.which, sensor.hw, sample));
        if (len < data.size()*4) return s = st::BUFFER_TOO_SMALL, true;
        std::memcpy(gp<void>(buf), data.data(), data.size()*4);
        info = data.size()*4;
        s = st::SUCCESS;
        return true;
    });
}
}  // namespace pn
