// The phone's microphone (microphone.hpp). A program that records gets its sound from Windows' audio service, which looks
// whether the user allows it (Settings > Privacy > Microphone); the memory here is for the service's own process only.
#include "microphone.hpp"

#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>

#include "../../driver/common/microphone.hpp"
#include "../deaths.hpp"
#include "../fs.hpp"
#include "../log.hpp"
#include "../registry.hpp"
#include "../vm.hpp"
#include "../win32k/session.hpp"
#include "../win32k/window.hpp"
#include "devices.hpp"
#include "sound.hpp"

namespace pn {
namespace {

using namespace microphone;

Shared* shared() {
    static Shared* s = [] {
        void* p = mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, win32k::kMicrophoneFd, 0);
        return p == MAP_FAILED ? nullptr : static_cast<Shared*>(p);
    }();
    return s;
}

void wake(Shared* s) { syscall(SYS_futex, reinterpret_cast<u32*>(&s->turn), FUTEX_WAKE, 0x7FFFFFFF, nullptr, nullptr, 0); }

// Who recorded has ended without a word: the microphone is to be closed.
void close_it(const Death& d) {
    Shared* s = shared();
    u32 pid = d.pid;
    if (!s || !pid || !s->running.compare_exchange_strong(pid, 0)) return;
    s->turn.fetch_add(1);
    wake(s);
    win32k::display().ev.notify_all();
    PN_INFO("[microphone] process %u recorded, and has ended", d.pid);
}

// POCKETNT_MICROPHONE=steps, for tests: instead of the app the host fills the memory with frames that count: the left one goes
// from 1 to 16000 and begins again, the right one is its negative. They come as from a phone: 1024 at once, and each second
// time 5 ms late.
void count() {
    Shared* s = shared();
    if (!s) return;
    constexpr u32 kBurst = 1024;
    u64 begun = 0, n = 0;
    auto now = [] {
        timespec t;
        clock_gettime(CLOCK_BOOTTIME, &t);
        return t.tv_sec * 1000000000ull + t.tv_nsec;
    };
    for (i16 v = 0;;) {
        const u32 turn = s->turn;
        if (!s->running) {
            s->writer = 0;
            syscall(SYS_futex, reinterpret_cast<u32*>(&s->turn), FUTEX_WAIT, turn, nullptr, nullptr, 0);
            begun = now(), n = 0;
            continue;
        }
        const u64 due = begun + ++n * kBurst * 1000000000ull / kRate + n % 2 * 5000000;
        if (const u64 t = now(); t < due) std::this_thread::sleep_for(std::chrono::nanoseconds(due - t));
        const u64 at = s->written;
        for (u32 i = 0; i < kBurst; ++i) {
            v = static_cast<i16>(v % 16000 + 1);
            ring(s)[(at + i) % kFrames] = {v, static_cast<i16>(-v)};
        }
        s->written_at = now();
        s->written.store(at + kBurst, std::memory_order_release);
        s->writer = 1;
    }
}

bool g_test = false;

}  // namespace

void microphone_host_init() {
    on_death(close_it);
    const char* test = std::getenv("POCKETNT_MICROPHONE");
    if (test && *test) g_test = true, std::thread(count).detach();
}

bool microphone_records() { return !g_test && shared() && shared()->running; }

NTSTATUS microphone_ioctl(u32 code, u64 out, u32 out_len, u64& info) {
    if (!shared()) return st::NO_MEMORY;
    if (!devices::may_change_devices("the memory for the microphone")) return st::ACCESS_DENIED;
    if (code == kTurn) {
        PN_INFO("[microphone] %s", shared()->running ? "a program records" : "nobody records any more");
        wake(shared());
        win32k::display().ev.notify_all();  // the host tells the app
        return st::SUCCESS;
    }
    if (code != kMap) return st::INVALID_DEVICE_REQUEST;
    if (out_len < 8) return st::BUFFER_TOO_SMALL;
    u64 base = 0;
    const NTSTATUS s = AddressSpace::get().map_view(base, kSize, MEM_MAPPED, PAGE_READWRITE, win32k::kMicrophoneFd, 0, true, nullptr);
    if (!nt_success(s)) return s;
    *gp<u64>(out) = base;
    info = 8;
    return st::SUCCESS;
}

bool microphone_is_on_the_drive() { return access(path_on_c(u"\\Windows\\System32\\" + std::u16string(microphone_plugin::kFile)).c_str(), F_OK) == 0; }

// Its endpoint is in the registry from the beginning (registry.cpp, recording_endpoint()).
void microphone_init() {
    if (!microphone_is_on_the_drive() || !speaker_is_on_the_drive() || !apps_are_installed()) return;
    announce_endpoint_plugin(microphone_plugin::kDevice, devices::guid("8d1e4c37-5a92-4f6b-b308-e64f217c905d"), true);
    PN_INFO("[microphone] there is a microphone");
}

}  // namespace pn
