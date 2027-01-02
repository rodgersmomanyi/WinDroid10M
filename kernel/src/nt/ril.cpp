#include "ril.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "../log.hpp"
#include "../phone.hpp"
#include "../vm.hpp"
#include "afd.hpp"

namespace pn {

namespace {

// The notifications that are sent here, of what an answer to a request says too: the slots, the registration, the signal.
constexpr u32 kSlotsChanged = 0x10000104, kRegistrationChanged = 0x1000010D, kSignalChanged = 0x10000114;
constexpr size_t kUnread = 64;  // a program that does not read is told no more than this

using Payload = std::vector<u8>;
using Sims = std::array<Sim, kSlots>;

struct RilState {
    std::mutex mu;
    std::deque<Payload> replies;
    // What it has been told, by an answer or a notification. Empty: it has not asked and hears of no change.
    Payload slots, registration[kSlots], signal[kSlots];
};

#pragma pack(push, 1)
struct RilReqHeader {
    u32 type;     // 3 = request
    u32 cmd_id;
    u64 context;
};

struct RilRespHeader {
    u32 type;        // 4 = response
    u32 result_code; // 1 = RIL_RESULT_OK, 2 = RIL_RESULT_ERROR
    u32 cmd_id;
    u64 context;
};

struct RilNotifyHeader {
    u32 type;  // 5 = notification
    u32 code;
};

// As CellularAPI.dll reads them. `params` has a bit for each field that is filled, from the second one on.
struct RilAccess { u32 size, params, system, kind; };
struct RilOperator { u32 size, params, system; char16_t name[32], short_name[16], digits[16], country[8]; };
struct RilNetworkCode { u32 size, params, executor, mcc, mnc, sid, nid, ri; };
struct RilRegistration {
    u32 size, params, executor, card, status;
    RilAccess access;
    u32 capabilities, reject;
    RilOperator current;
    u32 voice;
    RilNetworkCode code;
};
struct RilSignal { u32 size, params, executor, system, bars, strength, snr; };
struct RilApp { u32 size, params, handle, type; u8 more[0x134]; };
struct RilCard { u32 size, params, is_virtual; u8 iccid[10], pad[2]; u32 apps; RilApp app; };
struct RilLock { u32 size, params, card, key, state, tries, unblock_tries; };
#pragma pack(pop)
static_assert(sizeof(RilRegistration) == 0xEC && sizeof(RilSignal) == 0x1C && sizeof(RilCard) == 0x160 && sizeof(RilLock) == 0x1C);

constexpr u32 kCard = 0x100;  // the handle of the card in slot 0

template <typename T>
Payload bytes_of(const T& v) {
    Payload b(sizeof v);
    std::memcpy(b.data(), &v, sizeof v);
    return b;
}

Sims sims_now() {
    win32k::UserGuard g;
    Sims now;
    std::copy_n(phone().sims, kSlots, now.begin());
    return now;
}

// A second slot only if a card was in it when Windows first asked: how many there are is asked once, by each program.
u32 slots_of(const Sims& now) {
    u32 none = 0;
    const u32 n = now[1].there ? 2 : 1;
    return phone().slots.compare_exchange_strong(none, n) ? n : none;
}

Payload slots(const Sims& now) {
    const u32 n = slots_of(now);
    u32 s[3 + kSlots] = {(3 + n) * 4, 3, n};
    for (u32 i = 0; i < n; ++i) s[3 + i] = now[i].there ? 5 : 1;  // active, or off and empty
    Payload b(s[0]);
    std::memcpy(b.data(), s, b.size());
    return b;
}

// Windows knows nothing newer than LTE, and with no radio at all it shows one bar whatever the signal is: so that stands for the others.
u32 system_of(const Sim& s) { return !s.service ? 0 : s.radio == 2 ? 4 : s.radio == 3 ? 8 : 0x10; }

Payload registration(const Sims& now, u32 i) {
    const Sim& s = now[i];
    RilRegistration r{};
    r.size = sizeof r, r.executor = i, r.card = kCard + i;
    r.status = !s.service ? 1 : s.roaming ? 5 : 2;  // not registered, roaming, at home
    r.params = 7;
    r.access.size = sizeof r.access, r.current.size = sizeof r.current, r.code.size = sizeof r.code;
    if (const u32 system = system_of(s)) {
        r.access.params = 1, r.access.system = system;
        r.current.params = 0x10, r.current.system = system;
        r.params |= 8;
    }
    if (s.service && s.name[0]) {
        std::copy_n(s.name, std::size(r.current.name) - 1, r.current.name);
        std::copy_n(s.name, std::size(r.current.short_name) - 1, r.current.short_name);
        r.current.params |= 3;
    }
    u32 mcc = 0, mnc = 0;
    if (s.service && std::sscanf(s.network, "%3u%u", &mcc, &mnc) == 2) {
        for (u32 k = 0; s.network[k]; ++k) r.current.digits[k] = static_cast<u8>(s.network[k]);
        r.current.params |= 4;
        r.code.params = 7, r.code.executor = i, r.code.mcc = mcc, r.code.mnc = mnc;
        r.params |= 0x100;
    }
    if (r.current.params) r.params |= 0x40;
    return bytes_of(r);
}

Payload signal(const Sims& now, u32 i) {
    return bytes_of(RilSignal{sizeof(RilSignal), 7, i, system_of(now[i]), now[i].service ? now[i].bars : 0, 0, 0});
}

void push_reply(RilState& st, u32 result_code, u32 cmd_id, u64 ctx, const void* payload = nullptr, size_t plen = 0) {
    std::vector<u8> msg(sizeof(RilRespHeader) + plen);
    RilRespHeader hdr{4, result_code, cmd_id, ctx};
    std::memcpy(msg.data(), &hdr, sizeof(hdr));
    if (payload && plen) std::memcpy(msg.data() + sizeof(hdr), payload, plen);
    std::lock_guard lk(st.mu);
    st.replies.push_back(std::move(msg));
}

void push_error(RilState& st, const RilReqHeader& req) {
    u32 err[4] = {16, 0, 0x81000001u, 0};
    push_reply(st, 2, req.cmd_id, req.context, err, sizeof(err));
}

// The answer to a request, and what later changes are measured by.
void push_state(RilState& st, const RilReqHeader& req, Payload& told, Payload now) {
    push_reply(st, 1, req.cmd_id, req.context, now.data(), now.size());
    std::lock_guard lk(st.mu);
    told = std::move(now);
}

void notify(RilState& st, u32 code, Payload& told, Payload now) {
    if (told.empty() || told == now || st.replies.size() >= kUnread) return;
    Payload msg = bytes_of(RilNotifyHeader{5, code});
    msg.insert(msg.end(), now.begin(), now.end());
    st.replies.push_back(std::move(msg));
    told = std::move(now);
}

// The devices of this process that are open, and one thread that tells them of changes.
std::mutex g_mu;
std::vector<std::weak_ptr<RilState>> g_open;

void follow_phone() {
    Phone& p = phone();
    for (;;) {
        const u32 seq = p.changed.seq;
        const Sims now = sims_now();
        std::vector<std::shared_ptr<RilState>> open;
        {
            std::lock_guard lk(g_mu);
            std::erase_if(g_open, [](auto& w) { return w.expired(); });
            for (auto& w : g_open)
                if (auto st = w.lock()) open.push_back(std::move(st));
        }
        for (auto& st : open) {
            std::lock_guard lk(st->mu);
            if (!st->slots.empty()) notify(*st, kSlotsChanged, st->slots, slots(now));  // their number counts from the first answer on
            for (u32 i = 0; i < kSlots; ++i) {
                notify(*st, kRegistrationChanged, st->registration[i], registration(now, i));
                notify(*st, kSignalChanged, st->signal[i], signal(now, i));
            }
        }
        if (!open.empty()) retry_io();
        open.clear();
        p.changed.wait(seq, 3'600'000);
    }
}

}  // namespace

std::shared_ptr<File> ril_open(const std::u16string& device) {
    if (device != u"PNTRIL") return nullptr;
    auto f = std::make_shared<File>();
    f->dev = Device::Ril;
    auto st = std::make_shared<RilState>();
    f->state = st;
    {
        std::lock_guard lk(g_mu);
        g_open.push_back(st);
    }
    static std::once_flag once;
    std::call_once(once, [] { std::thread(follow_phone).detach(); });
    PN_INFO("[ril] opened virtual RIL device");
    return f;
}

NTSTATUS ril_read(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len) {
    return submit_io(c, f, 0, [w = std::weak_ptr<File>(f), buf, len](NTSTATUS& s, u64& info, NTSTATUS end) {
        auto file = w.lock();
        if (end || !file) return s = end ? end : 0xC0000120, true;
        auto& st = *std::static_pointer_cast<RilState>(file->state);
        std::lock_guard lk(st.mu);
        if (st.replies.empty()) return false;
        const auto& m = st.replies.front();
        const u32 n = std::min<u32>(len, static_cast<u32>(m.size()));
        if (n) std::memcpy(gp<void>(buf), m.data(), n);
        info = n;
        s = len < m.size() ? st::BUFFER_OVERFLOW : st::SUCCESS;
        st.replies.pop_front();
        return true;
    });
}

NTSTATUS ril_write(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len) {
    if (len < sizeof(RilReqHeader)) return st::INVALID_PARAMETER;
    RilReqHeader req{};
    std::memcpy(&req, gp<void>(buf), sizeof(req));
    const u32 plen = len - static_cast<u32>(sizeof(RilReqHeader));
    u32 p0 = 0, p1 = 0, p2 = 0;
    if (plen >= 4) std::memcpy(&p0, gp<u8>(buf) + sizeof(RilReqHeader), 4);
    if (plen >= 8) std::memcpy(&p1, gp<u8>(buf) + sizeof(RilReqHeader) + 4, 4);
    if (plen >= 12) std::memcpy(&p2, gp<u8>(buf) + sizeof(RilReqHeader) + 8, 4);
    PN_INFO("[ril] req type=%u cmd=%u (0x%x) plen=%u p=[0x%x, 0x%x, 0x%x] ctx=0x%llx",
            req.type, req.cmd_id, req.cmd_id, plen, p0, p1, p2,
            static_cast<unsigned long long>(req.context));
    auto& st = *std::static_pointer_cast<RilState>(f->state);

    switch (req.cmd_id) {
        case 3:  // RIL_EnableNotifications
        case 4:  // RIL_DisableNotifications
        case 10: // RIL_SetNotificationFilterState
        case 38: // RIL_SetExecutorConfig: which card an executor uses, and here that is the one in its slot
            push_reply(st, 1, req.cmd_id, req.context);
            break;
        case 5: {  // RIL_GetDriverVersion -> u32 (major << 16) | minor
            u32 ver = 0x00020000u;  // RIL v2.0
            push_reply(st, 1, req.cmd_id, req.context, &ver, sizeof(ver));
            break;
        }
        case 6: {  // RIL_GetDevCaps(dwCapsType = p0)
            if (p0 == 5) {  // RIL_CAPSTYPE_RADIOCONFIGURATION: u32 count + 16-byte entries
                const bool two = slots_of(sims_now()) == 2;
                u32 resp[5] = {
                    1u,           // count = 1
                    0u,           // config index / flags
                    two ? 5u : 1u,  // 5 = two executors, 1 = one
                    0x0000003Fu,  // executor 0 capabilities
                    two ? 0x3Fu : 0u  // executor 1 capabilities
                };
                push_reply(st, 1, req.cmd_id, req.context, resp, sizeof(resp));
            } else {
                push_error(st, req);
            }
            break;
        }
        case 7: {  // RIL_GetDeviceInfo(exec=p0, infoType=p1) -> NUL-terminated UTF-16 string
            static constexpr char16_t kInfo[] = u"000000000000000";
            push_reply(st, 1, req.cmd_id, req.context, kInfo, sizeof(kInfo));
            break;
        }
        case 8: {  // RIL_GetEquipmentState -> u32. With 3 the status bar shows no service whatever the registration says; with 2 the bars
            u32 eq = 2u;
            push_reply(st, 1, req.cmd_id, req.context, &eq, sizeof(eq));
            break;
        }
        case 12:  // RIL_EnumerateSlots -> { cbSize, dwParams=3, dwNumSlots, dwSlotState[] }
            push_state(st, req, st.slots, slots(sims_now()));
            break;
        case 13: {  // RIL_GetCardInfo(slot): a card with one application, a USIM. Its number is known to Android only.
            if (p0 >= kSlots || !sims_now()[p0].there) {
                push_error(st, req);
                break;
            }
            RilCard card{};
            card.size = sizeof card, card.params = 0xC, card.apps = 1;  // the number of applications, and these
            card.app.size = sizeof card.app, card.app.params = 3, card.app.handle = kCard + p0, card.app.type = 3;
            push_reply(st, 1, req.cmd_id, req.context, &card, sizeof card);
            break;
        }
        case 21: {  // RIL_GetUiccLockState(card, key): none, for the app tells of no card that Android still asks a PIN for
            if (p0 - kCard >= kSlots || !sims_now()[p0 - kCard].there) {
                push_error(st, req);
                break;
            }
            const RilLock lock{sizeof(RilLock), 3, p0, p1, 0, 0, 0};
            push_reply(st, 1, req.cmd_id, req.context, &lock, sizeof lock);
            break;
        }
        case 37: {  // RIL_GetRadioConfiguration -> u32 config index
            u32 idx = 0;
            push_reply(st, 1, req.cmd_id, req.context, &idx, sizeof(idx));
            break;
        }
        case 44:  // RIL_GetCurrentRegStatus(executor)
            if (p0 < kSlots) push_state(st, req, st.registration[p0], registration(sims_now(), p0));
            else push_error(st, req);
            break;
        case 45:  // RIL_GetSignalQuality(executor)
            if (p0 < kSlots) push_state(st, req, st.signal[p0], signal(sims_now(), p0));
            else push_error(st, req);
            break;
        default:  // calls and messages, too: Android lets no app make them in Windows' place
            push_error(st, req);
            break;
    }
    retry_io();
    complete_io(c, c.arg(1), c.arg(4), st::SUCCESS, len);
    return st::SUCCESS;
}

std::shared_ptr<File> wwan_open(const std::u16string& device) {
    if (device != u"WWANPROT") return nullptr;
    auto f = make_fd_file(-1, false, Device::Wwan);
    attach_endpoint(*f, -1);
    return f;
}

NTSTATUS wwan_ioctl(Call& c, u32 code, u64 out, u32 out_len) {
    if (code == 0x12C824 && out_len >= 4) {  // how many adapters
        *gp<u32>(out) = 0;
        complete_io(c, c.arg(1), c.arg(4), st::SUCCESS, 4);
        return st::SUCCESS;
    }
    PN_REFUSED("[wwan] request %x (%u bytes back) not supported", code, out_len);
    return st::NOT_SUPPORTED;
}

}  // namespace pn
