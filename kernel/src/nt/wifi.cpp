// The Wi-Fi driver as Windows' WLAN service sees it (nwifi.sys: \\.\NativeWiFiP\{adapter}). The service, its settings page
// and the action centre are Windows' own; only what a radio would do is done here, and Android has the radio. So the
// networks around are those that Android sees, the network that Android uses can be joined at once, and any other only by
// Android, which asks the user.
//
// The requests are the native 802.11 ones of windot11.h, as wlanmsm.dll sends them. What is asked has {0} for input, what
// is set {1, value} and a status for output; the values have the structure of the OID of that name. What happens is told
// by reads that wait (Dot11MsmSecurityPacketParser): {u32 what, u32 bytes, bytes}.
#include "wifi.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "../boot.hpp"
#include "../deaths.hpp"
#include "../log.hpp"
#include "../ke.hpp"
#include "../phone.hpp"
#include "../registry.hpp"
#include "../win32k/host.hpp"
#include "../win32k/window.hpp"
#include "afd.hpp"
#include "devices.hpp"
#include "ndis.hpp"
#include "nsi.hpp"

namespace pn {

namespace {

// ---- what Android tells -----------------------------------------------------------------------

enum Security : u8 { kOpen, kPassword, kEnterprise };

struct Network {
    bool here = false;  // the one that Android uses
    u8 security = kOpen;
    u8 length = 0, ssid[32] = {};
    i32 dbm = -50;
    u32 mhz = 2437;
    std::string name() const { return {reinterpret_cast<const char*>(ssid), length}; }
};

constexpr u32 kMost = 48;
struct Air {  // of the session; the user lock guards it
    std::atomic<u32> news{0};
    std::atomic<u32> back{0};     // how often the user has come back from Android's networks
    u64 shown[3] = {};            // when they were last asked for, the newest first; 0 again when Android's network is another
    std::atomic<u32> adapter{0};  // 1 Windows gets it, 2 it does not; 0 not known yet
    std::atomic<u64> down{0};     // so long the interface is down at the most, whatever Android's is; 0 it is not
    std::atomic<u32> open{0};     // the process that has the adapter open, which is WlanSvc's; 0 there is none
    std::atomic<bool> joined{false};  // it has joined a network
    std::atomic<u64> left{0};     // when WlanSvc left one, or Android's network was another after that; 0 it is of no account
    bool told = false;  // by a line of the app's
    bool on = true;
    u32 count = 0;
    Network all[kMost];
};
Air& air() { return win32k::shared_state<Air>(win32k::SLOT_WIFI); }
u32 news() { return air().news + phone().network; }

// The user is no longer in Android's panel, or it was not opened.
void came_back() { ++air().back, ++air().news; }

// A program is online when the phone is, whatever WlanSvc makes of it. Wcmsvc tells apps of a connection over Wi-Fi only if
// WlanSvc has joined a network, so before that, and when it has left one and does not join the next one soon, Android's
// network is behind the adapter with the cable, as it is without a Wi-Fi adapter (wifi_apart).
//
// Windows' network manager, and with it the page of networks, looks again only when an interface goes down or up. So this
// one does both when WlanSvc joins, as an adapter's does, for the moment that WlanSvc takes; and not for long if WlanSvc
// hangs then or is ended (wifi_host_init).
constexpr u64 kApart = 3000;       // ms
constexpr u64 kDownAtMost = 3000;  // ms
void interface_down(bool yes) {
    if (!air().down.exchange(yes ? win32k::now_ms() + kDownAtMost : 0) == !yes) return;
    PN_INFO("[wifi] the interface is %s", yes ? "down, as Windows joins" : "up again");
    ++phone().network;
    phone().changed.notify_all();
}

struct Around {
    bool on = true;
    bool nameless = false;  // the app has not said which network Android uses, or not yet
    std::vector<Network> all;
    const Network* here() const {
        for (auto& n : all) if (n.here) return &n;
        return nullptr;
    }
};
Around around() {
    Around r;
    {
        win32k::UserGuard g;
        const Air& a = air();
        if (a.told) r.on = a.on, r.all.assign(a.all, a.all + a.count);
        // Android can be in a Wi-Fi network and use another one for the internet, mobile data for instance: that counts.
        const char* line = phone().network_line;
        if (*line && std::strncmp(line, "wifi", 4) != 0)
            for (Network& n : r.all) n.here = false;
    }
    // Android may use a network without the app being allowed to know which: it gets a name that says nothing.
    if (!r.here())
        for (const Interface& i : interfaces(true))
            if (i.type == 71 && i.up) {
                Network n;
                n.here = r.on = true, n.length = 5;
                std::memcpy(n.ssid, "Wi-Fi", 5);
                r.all.insert(r.all.begin(), n);
                r.nameless = true;
            }
    return r;
}

// An access point's address is none of Windows' business: its location service would send it to Microsoft. Windows tells
// access points apart by it, so there is one of the network's name, marked as one that nobody gave to a device.
void address_of(const std::string& ssid, u8 (&mac)[6]) {
    u64 h = 0xCBF29CE484222325;
    for (char c : ssid) h = (h ^ static_cast<u8>(c)) * 0x100000001B3;
    mac[0] = 2;
    std::memcpy(mac + 1, &h, 5);
}

// Windows' percent of a signal, -100 to -50 dBm.
u32 quality(i32 dbm) { return static_cast<u32>(std::clamp(dbm + 100, 0, 50) * 2); }

// ---- the structures of windot11.h -------------------------------------------------------------

struct Bytes : std::string {
    template <class T>
    Bytes& put(T v) { return append(reinterpret_cast<const char*>(&v), sizeof v), *this; }
    Bytes& raw(const void* p, size_t n) { return append(static_cast<const char*>(p), n), *this; }
    Bytes& zero(size_t n) { return append(n, '\0'), *this; }
    template <class T>
    void at(size_t where, T v) { std::memcpy(data() + where, &v, sizeof v); }
};

constexpr u32 kPort = 1;  // the one connection there is
constexpr u32 kPhys[] = {6 /*ERP: 802.11g*/, 7 /*HT: n*/, 8 /*VHT: ac*/};
u32 phy_of(const Network& n) { return n.mhz >= 5000 ? 2 : 1; }

// DOT11_PHY_ATTRIBUTES: what a radio of the kind can do. Only its kind and its rates are shown anywhere.
Bytes phy_attributes(u32 phy, bool on) {
    static constexpr u8 kRates[] = {2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108};  // in 500 kbit/s
    Bytes b;
    b.put<u8>(0x80).put<u8>(1).put<u16>(0x444);
    b.put(kPhys[phy]).put<u8>(1).put<u8>(on).put<u8>(0).put<u8>(0).put<u32>(2346).put<u32>(1).put<u32>(1);
    b.zero(12);                // of the kind: nothing special
    b.put<u32>(1).put<u32>(100).zero(28);  // power levels, mW
    b.put<u32>(sizeof kRates);
    for (u32 i = 0; i < sizeof kRates; ++i) b.put(kRates[i]).put<u8>(0).put<u16>(kRates[i]);
    b.zero((126 - sizeof kRates) * 4);
    for (int twice : {0, 1}) b.raw(kRates, sizeof kRates).zero(255 - sizeof kRates), (void)twice;
    b.resize(0x444);
    return b;
}

// The elements of a network's beacon that Windows reads: the name, the rates, the channel, and the security, from which it
// knows whether to ask for a password. It does not know SAE (WPA3): that looks like WPA2 to it, for which it asks for a
// password just the same, and Android does the rest.
Bytes elements(const Network& n) {
    Bytes e;
    e.put<u8>(0).put(n.length).raw(n.ssid, n.length);
    static constexpr u8 kRates[] = {1, 8, 0x82, 0x84, 0x8B, 0x96, 0x24, 0x30, 0x48, 0x6C};
    e.raw(kRates, sizeof kRates);
    if (n.mhz < 5000) e.put<u8>(3).put<u8>(1).put(static_cast<u8>(n.mhz == 2484 ? 14 : (n.mhz - 2407) / 5));
    if (n.security != kOpen) {
        static constexpr u8 kRsn[] = {0x30, 20, 1, 0, 0, 0x0F, 0xAC, 4 /*CCMP*/, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC};
        // Whatever a network wants, a password or an account, is asked by Android. For Windows it is always a password, one
        // that pntwifi.dll's profile of the network has.
        e.raw(kRsn, sizeof kRsn).put<u8>(2).put<u16>(0);
    }
    return e;
}
u16 capability(const Network& n) { return n.security == kOpen ? 1 : 0x11; }  // an access point, with privacy

// DOT11_BSS_ENTRY
void add_network(Bytes& b, const Network& n) {
    const Bytes e = elements(n);
    u8 mac[6];
    address_of(n.name(), mac);
    b.put(phy_of(n)).put<u32>(n.mhz * 1000).zero(8).raw(mac, 6).zero(2).put<u32>(1 /*infrastructure*/);
    b.put(n.dbm).put(quality(n.dbm)).put<u8>(1).zero(1).put<u16>(100);
    const u64 now = system_time_100ns();
    b.put(now / 10).put(now).put(capability(n)).zero(2).put(static_cast<u32>(e.size())).append(e);
}

// ---- the adapter ------------------------------------------------------------------------------

// DOT11_ASSOC_STATUS
constexpr u32 kByWindows = 7 /*DISASSOCIATED_BY_OS*/, kAssociationLost = 0xC /*ROAMING_ASSOCIATION_LOST*/;
constexpr u32 kOver = 0x1000000;  // nwifi.sys' own: all ports are down, and no other access point is looked for

void tell_soon(u32 ms = 50);

struct Opened {
    enum { Adapter, Android } what;  // the adapter for WlanSvc, or the file for pntwifi.dll
};
struct Radio : Opened {
    std::mutex mu;
    std::deque<std::string> messages;
    std::string wanted, joined;  // names; empty: none
    u8 bssid[6] = {};
    u32 mode = 4, phy = 0;
    u32 seen = 0;  // of the news
    u32 quality = 0;
    bool on[std::size(kPhys)] = {true, true, true};  // Windows' own switch, for each kind of radio
    bool android_on = true;                          // as Android had it last
    u64 opened = win32k::now_ms();

    // Windows has it on although Android has it off: as WlanSvc starts, which sets the switch as it was in the last session, or
    // for as long as the user who has turned it on is in Android's panel.
    bool unlike = false, asked = false;
    u32 asked_back = 0;  // Air's, as it was

    // Windows has asked for a network that Android is not in. The user chooses it in Android, in the panel that the app
    // opens, and it is not known which one they take there. This is open until Android is in another network than `from`,
    // or until the time is over: soon after the user has come back, but later if Android is between two networks then.
    static constexpr u64 kPatience = 60'000, kUnchanged = 3'000, kBetween = 12'000;  // ms
    bool joining = false;
    std::string from;
    u64 until = 0;
    u32 back = 0;       // Air's, as it was
    u64 closed = 0;     // when the user came back
    u64 ends = 0;       // when it is over as things are now
    u32 connects = 0;   // how often Windows has asked for a network

    // What happens at once here takes a radio its time, and Windows' programs are written for that: the answer to WlanSvc's
    // request, then the association, and the interface is up when WlanSvc has dealt with it.
    static constexpr u64 kAssociation = 150, kLink = 250;  // ms
    u64 quiet = 0;  // until when WlanSvc is told nothing

    ~Radio() { if (what == Adapter) leave(), interface_down(false); }

    void message(u32 what, const std::string& data) {
        Bytes m;
        m.put(what).put(static_cast<u32>(data.size())).append(data);
        messages.push_back(m);
    }
    void turn(u32 i, bool to) {  // DOT11_PHY_STATE_PARAMETERS
        if (on[i] == to) return;
        on[i] = to;
        message(7, Bytes().put<u8>(0x80).put<u8>(1).put<u16>(0xC).put(i).put<u8>(1).put<u8>(to).zero(2));
    }
    void turn_all(bool to) {
        for (u32 i = 0; i < std::size(kPhys); ++i) turn(i, to);
    }
    void signal(u32 percent) {  // DOT11_LINK_QUALITY_PARAMETERS and one entry
        quality = percent;
        message(8, Bytes().put<u8>(0x80).put<u8>(1).put<u16>(0xC).put<u32>(1).put<u32>(0xC).raw(bssid, 6).put(static_cast<u8>(percent)));
    }
    // The port is down: {who, port, why (DOT11_ASSOC_STATUS), 0}
    void leave() {
        if (!joined.empty() && air().joined.exchange(false)) {
            air().left = win32k::now_ms();
            phone().changed.notify_all();
        }
        joined.clear();
    }
    void left(u32 why) {
        leave();
        interface_down(false);
        message(1, Bytes().raw(bssid, 6).zero(2).put(kPort).put(why).put<u32>(0));
    }
    // How joining went: {.., why not}
    void complete(u32 why) { message(9, Bytes().zero(0x10).put(why).zero(4)); }
    void wait_for_android(const Around& a) {
        joining = true, from = a.here() ? a.here()->name() : "";
        ends = until = win32k::now_ms() + kPatience, back = air().back, closed = 0;
        air().left = 0;  // it will take a while, and Android is still in its network
        ++phone().network;
        phone().changed.notify_all();
    }
    void still_joining(const Around& a) {
        const Network* n = a.here();
        const u64 now = win32k::now_ms();
        if (back != air().back) back = air().back, closed = now;
        ends = closed ? std::min(until, closed + (n && n->name() == from ? kUnchanged : kBetween)) : until;
        if (n && n->name() == wanted) return joining = false, association(*n);
        // Another one than Windows wants: this has failed, and pntwifi.dll asks for that one next.
        if ((n && !a.nameless && n->name() != from) || !a.on || now >= ends) joining = false;
    }
    // What changed in the air since the last look.
    void look() {
        const u32 now = news();
        if (now == seen && !joining && !unlike) return;
        seen = now;
        const Around a = around();
        if (a.on != android_on) turn_all(android_on = a.on), unlike = false;
        if (unlike && (!asked || asked_back != air().back)) {
            unlike = false;
            if (!a.on) turn_all(false);
        }
        if (joining) return still_joining(a);
        if (joined.empty()) return;
        const Network* n = a.here();
        if (!n || n->name() != joined) left(kAssociationLost);  // and looks for another access point until Windows ends that
        else if (pn::quality(n->dbm) != quality) signal(pn::quality(n->dbm));
    }
    // The network is joined: {who, port, two flags} and DOT11_ASSOCIATION_COMPLETION_PARAMETERS, then the end.
    void association(const Network& n) {
        const bool secure = n.security != kOpen;
        joined = wanted, quiet = win32k::now_ms() + kAssociation;
        air().joined = true;
        interface_down(true);
        tell_soon(kAssociation + 5);
        address_of(joined, bssid);
        // What the station and the access point have said of themselves: Windows takes the cipher from there.
        const Bytes e = elements(n);
        const Bytes request = Bytes().put(capability(n)).put<u16>(10).raw(e.data(), e.size());
        const Bytes beacon = Bytes().zero(8).put<u16>(100).put(capability(n)).raw(e.data(), e.size());
        constexpr u32 kSize = 0x60;
        const u32 request_at = kSize + 4, beacon_at = request_at + static_cast<u32>(request.size());
        Bytes b;
        b.raw(bssid, 6).zero(2).put(kPort).put<u32>(0).put<u32>(0);
        b.put<u8>(0x80).put<u8>(2).put<u16>(kSize).raw(bssid, 6).zero(2).put<u32>(0 /*success*/).zero(4);
        b.put(request_at).put(static_cast<u32>(request.size())).zero(8 /*the answer*/).put(beacon_at).put(static_cast<u32>(beacon.size())).zero(8);
        b.put<u32>(secure ? 7 : 1).put<u32>(secure ? 4 : 0).put<u32>(secure ? 4 : 0);
        b.put(kSize).put<u32>(4);  // the list of radios in use
        b.put<u8>(0).put<u8>(1 /*bPortAuthorized*/).zero(2).put<u32>(0).put<u32>(0).put<u32>(0).put<u32>(0).put<u32>(0);
        b.put(phy_of(n)).append(request).append(beacon);
        message(0, b);
        complete(0);
        if (secure) {
            // The exchange of keys, which Windows leaves to the driver: it began, and it went well. {who, port, status, why}
            const Bytes who = Bytes().raw(bssid, 6).zero(2).put(kPort);
            message(0xA, who);
            message(0xB, Bytes().raw(who.data(), who.size()).put<u32>(0).put<u32>(0));
        }
        signal(pn::quality(n.dbm));
    }
};
Radio& radio(const File& f) { return *std::static_pointer_cast<Radio>(f.state); }
// Whether Windows' settings are in front: an app that is not suspended. A scan is then for their page of networks, as
// Windows scans by itself only at the start and for the action centre.
bool settings_in_front() {
    ke::Guard g;
    for (const ke::Cell* p : ke::processes()) {
        if (p->end_by || p->ended || win32k::str(p->nt_path).find(u"\\SystemSettings.Phone.exe") == std::u16string::npos) continue;
        bool frozen = false;
        for (const ke::Job* j = p->job; j; j = j->parent) frozen |= j->frozen;
        if (!frozen) return true;
    }
    return false;
}

// Which network Android uses, and whether its Wi-Fi is on, no app decides but the user, in Android's own panel (W panel,
// phone.hpp). The app opens it if the user sees the app, and says when it is closed: W back. One wish can come here in
// several requests: a switch for each radio, or a network left and the next one asked for.
//
// WlanSvc does these things for any program, and one that does them again and again must not keep the user in that panel. So
// there are three within a minute, unless Android's network has changed, and then it is as if the app had not opened it.
void show_android(const char* why) {
    const u64 now = win32k::now_ms();
    bool often = false;
    {
        win32k::UserGuard g;
        u64(&shown)[3] = air().shown;
        if (shown[0] && now - shown[0] < 2000) return;
        often = shown[2] && now - shown[2] < 60'000;
        if (!often) shown[2] = shown[1], shown[1] = shown[0], shown[0] = now;
    }
    PN_INFO("[wifi] %s: %s", why, often ? "not again, there were three within a minute" : "Android's panel");
    if (!often) {
        win32k::tell_display("W panel");
        return;
    }
    came_back();
    tell_soon();
}

bool is(const File& f, decltype(Opened::what) what) { return f.state && std::static_pointer_cast<Opened>(f.state)->what == what; }

// After the request at hand has its answer: before that the service does not expect the news.
void tell_soon(u32 ms) {
    std::thread([ms] { ::usleep(ms * 1000); retry_io(); }).detach();
}

// Ends a wish when its time is over; the app's lines end it before that. Of this one wish only, a next one has its own.
void keep_looking(const std::shared_ptr<File>& f, u32 wish) {
    std::thread([w = std::weak_ptr<File>(f), wish] {
        Phone& p = phone();
        for (;;) {
            const u32 seq = p.changed.seq;
            u64 end = 0;
            {
                auto file = w.lock();
                if (!file) return;
                Radio& r = radio(*file);
                std::lock_guard lk(r.mu);
                if (r.connects != wish) return;
                r.look();
                if (r.joining) end = r.ends;
            }
            retry_io();
            const u64 now = win32k::now_ms();
            if (!end) return;
            if (now < end) p.changed.wait(seq, end - now);
        }
    }).detach();
}

// The answer to a request for a network. That it failed stands in there; a request that fails itself is another thing.
bool connected(u64 out, u32 out_len, u64& info, bool yes) {
    std::memset(gp<void>(out), 0, out_len);
    if (out_len >= 4 && !yes) *gp<u32>(out) = 0xC0000001;
    return info = out_len, true;
}

NTSTATUS answer(const std::string& data, u64 out, u32 out_len, u64& info) {
    info = std::min<u64>(data.size(), out_len);
    std::memcpy(gp<void>(out), data.data(), info);
    return data.size() > out_len ? st::BUFFER_OVERFLOW : st::SUCCESS;
}

// What of the adapter can be asked. False: nothing is known of that.
bool query(Radio& r, u32 code, u32 out_len, Bytes& b) {
    switch (code) {
        case 0x12400C:  // DOT11_OPERATION_MODE_CAPABILITY: {0, version 2.0, buffers, extensible station}
            b.put<u32>(0).put<u32>(2).put<u32>(0).put<u32>(64).put<u32>(64).put<u32>(4);
            return true;
        case 0x12C328:  // table sizes: SSIDs for a scan, desired BSSIDs, SSIDs, excluded and exempted addresses, keys...
            for (u32 v : {4, 1, 1, 4, 32, 32, 4, 16, 16, 4, 0}) b.put(v);
            return true;
        case 0x124074:  // DOT11_SUPPORTED_PHY_TYPES
            b.put<u32>(std::size(kPhys)).put<u32>(std::size(kPhys));
            for (u32 v : kPhys) b.put(v);
            return true;
        case 0x124364: b = phy_attributes(r.phy, r.on[r.phy]); return true;
        case 0x12C010: b.put<u32>(0).put(r.mode); return true;
        case 0x124390: case 0x12C330: {  // DOT11_AUTH_CIPHER_PAIR_LIST: open and shared with and without WEP, WPA, WPA2
            static constexpr u32 kPairs[][2] = {{1, 0}, {1, 1}, {1, 5}, {1, 0x101}, {2, 1}, {2, 5}, {2, 0x101}, {3, 2}, {3, 4},
                                                {4, 2}, {4, 4}, {6, 2}, {6, 4}, {7, 2}, {7, 4}};
            b.put<u8>(0x80).put<u8>(1).put<u16>(0x14).put<u32>(std::size(kPairs)).put<u32>(std::size(kPairs));
            for (auto& p : kPairs) b.put(p[0]).put(p[1]);
            return true;
        }
        case 0x124106: {  // {bytes, bytes in all, networks}
            Bytes list;
            for (const Network& n : around().all) add_network(list, n);
            const bool fits = list.size() + 8 <= out_len;
            b.put(static_cast<u32>(fits ? list.size() : 0)).put(static_cast<u32>(list.size())).append(list);
            return true;
        }
        case 0x1240E4: b.raw(r.bssid, 6); return true;
        case 0x1240EC: b.put(static_cast<u32>(r.wanted.size())).append(r.wanted).resize(0x24); return true;
        case 0x1240F0: b.put<u32>(1); return true;                         // infrastructure
        case 0x12C1D4: b.put<u32>(r.on[r.phy]); return true;                     // the switch in Windows
        case 0x124360: b.put<u32>(1); return true;                         // a switch on the case
        case 0x12C334: b.put(r.phy); return true;
        case 0x1241F8: {
            const Around a = around();
            const Network* n = a.here();
            b.put<i32>(n ? n->dbm : -100);
            return true;
        }
        case 0x12C0B0: case 0x12C174: {                                    // channel, frequency
            const Around a = around();
            const Network* n = a.here();
            const u32 mhz = n ? n->mhz : 2437;
            b.put(code == 0x12C174 ? mhz : mhz >= 5000 ? (mhz - 5000) / 5 : (mhz - 2407) / 5);
            return true;
        }
        case 0x124054: b.raw(kHiddenMac, 6); return true;
        case 0x12852C: b.put<u32>(8).put<u32>(0); return true;              // {bytes, bands with a radio of their own}
        case 0x128530: b.put<u8>(0x80).put<u8>(1).put<u16>(8).put<u32>(0).zero(out_len > 8 ? out_len - 8 : 0); return true;  // virtual adapters
        // Power saving, other abilities, a number of virtual adapters, safe mode, all abilities once more: none.
        case 0x1284E8: case 0x124504: case 0x12C370: case 0x128528: b.zero(out_len); return true;
    }
    return false;
}

}  // namespace

bool has_wifi_adapter() { return air().adapter == 1; }

void wifi_init() {
    if (air().adapter) return;
    auto may_start = [](const std::u16string& service) {
        std::shared_ptr<RegNode> key;
        if (!nt_success(reg_open(u"\\REGISTRY\\MACHINE\\SYSTEM\\CurrentControlSet\\Services\\" + service, false, key))) return false;
        const RegValue* v = reg_value(*key, u"Start");
        constexpr u8 kDisabled = 4;
        return v && v->data.size() >= 4 && v->data[0] < kDisabled;
    };
    const char* wish = std::getenv("POCKETNT_WIFI");  // for tests: 1 or 0, whatever the drive has
    const bool yes = wish ? *wish == '1' : may_start(u"WlanSvc") && may_start(u"pntwifi");
    air().adapter = yes ? 1 : 2;
    if (yes) announce_adapters();
    PN_INFO("[wifi] Windows gets %s", yes ? "a Wi-Fi adapter" : "no Wi-Fi adapter: its services for one are not on this drive or disabled");
}

bool wifi_line(const char* text) {
    if (std::strcmp(text, "back") == 0) {
        came_back();
        PN_INFO("[phone] back from Android's networks");
        return true;
    }
    Air next;
    int on = 0, used = 0;
    if (std::sscanf(text, "%d%n", &on, &used) != 1) return false;
    next.on = on;
    int here, security, dbm, mhz, start, end;
    while (next.count < kMost) {
        text += used, used = start = end = 0;
        if (std::sscanf(text, "%d %d %d %d %n%*s%n", &here, &security, &dbm, &mhz, &start, &end) != 4 || end <= start || (end - start) % 2 || end - start > 64) break;
        Network& n = next.all[next.count++];
        n.here = here, n.security = static_cast<u8>(std::clamp<int>(security, kOpen, kEnterprise)), n.dbm = dbm;
        if (mhz >= 2400 && mhz <= 7200) n.mhz = static_cast<u32>(mhz);  // Android says -1 when it does not know
        n.length = static_cast<u8>((end - start) / 2);
        for (int i = 0; i < n.length; ++i) {
            const char two[3] = {text[start + 2 * i], text[start + 2 * i + 1], 0};
            n.ssid[i] = static_cast<u8>(std::strtoul(two, nullptr, 16));
        }
        used = end;
    }
    win32k::UserGuard g;
    Air& a = air();
    const auto used_of = [](const Air& a) {
        for (u32 i = 0; i < a.count; ++i) if (a.all[i].here) return a.all[i].name();
        return std::string();
    };
    if (a.on != next.on || used_of(a) != used_of(next)) std::fill(std::begin(a.shown), std::end(a.shown), 0);
    a.told = true, a.on = next.on, a.count = next.count;
    std::copy(next.all, next.all + next.count, a.all);
    ++a.news;
    PN_INFO("[phone] Wi-Fi is %s, with %u networks", on ? "on" : "off", next.count);
    return true;
}

// What pntwifi.dll reads (driver/wifi): the network that Android uses, once it is another than the last one that it got.
struct Present {
    u32 security = 0, length = 0;  // without a network 0
    u8 ssid[32] = {};
    bool operator==(const Present&) const = default;
};
struct Watcher : Opened {
    std::optional<Present> last;
    u32 back = 0;
};
// From pntwifi.dll: the user has made Windows forget a network that is around.
constexpr u32 kForgotten = 0x12FF00;

std::shared_ptr<File> wifi_open(const std::u16string& device) {
    if (device.compare(0, 11, u"NATIVEWIFIP") != 0 || !has_wifi_adapter()) return nullptr;
    // For WlanSvc and pntwifi.dll. Programs ask WlanSvc; here they would get the network's name, and could end the connection.
    if (!devices::may_change_devices("the Wi-Fi adapter")) return nullptr;
    const bool for_us = device == u"NATIVEWIFIP\\ANDROID";
    if (device.size() > 12 && !for_us) {
        const std::vector<Interface> all = interfaces();
        if (std::none_of(all.begin(), all.end(), [&](const Interface& i) { return i.type == 71 && device.substr(12) == i.guid; })) return nullptr;
    }
    auto f = make_fd_file(-1, false, Device::Wifi);
    if (for_us) {
        auto w = std::make_shared<Watcher>();
        w->what = Opened::Android, w->back = air().back;
        f->state = w;
        retry_with_network();
    } else if (device.size() > 12) {
        auto r = std::make_shared<Radio>();
        r->what = Opened::Adapter;
        r->seen = news();
        r->android_on = around().on;
        for (bool& on : r->on) on = r->android_on;
        f->state = r;
        air().open = static_cast<u32>(getpid()) * 8;
        retry_with_network();
    }
    attach_endpoint(*f, -1);
    return f;
}

NTSTATUS wifi_read(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len) {
    if (!f->state) return st::INVALID_DEVICE_REQUEST;
    if (is(*f, Opened::Android)) return submit_io(c, f, 0, [w = std::weak_ptr<File>(f), buf, len](NTSTATUS& s, u64& info, NTSTATUS end) {
        auto file = w.lock();
        if (end || !file) return s = end ? end : 0xC0000120, true;
        Present p;
        const Around a = around();
        if (const Network* n = a.here()) {
            p.security = n->security == kOpen ? kOpen : kPassword, p.length = n->length;
            std::memcpy(p.ssid, n->ssid, n->length);
        }
        // Told again when the user comes back from Android's networks: Windows may have left the network, or have Wi-Fi off.
        auto& watcher = *std::static_pointer_cast<Watcher>(file->state);
        if (watcher.last == p && watcher.back == air().back) return false;
        watcher.last = p, watcher.back = air().back;
        s = answer({reinterpret_cast<const char*>(&p), sizeof p}, buf, len, info);
        return true;
    });
    return submit_io(c, f, 0, [w = std::weak_ptr<File>(f), buf, len](NTSTATUS& s, u64& info, NTSTATUS end) {
        auto file = w.lock();
        if (end || !file) return s = end ? end : 0xC0000120, true;
        Radio& r = radio(*file);
        std::lock_guard lk(r.mu);
        r.look();
        if (r.messages.empty() || win32k::now_ms() < r.quiet) return false;
        const std::string& m = r.messages.front();
        PN_INFO("[wifi] message %u, %zu bytes, room for %u", *reinterpret_cast<const u32*>(m.data()), m.size(), len);
        s = answer(len < m.size() ? m.substr(0, 8) : m, buf, len, info);  // {what, bytes}: it is read again with more room
        if (len < m.size()) s = st::BUFFER_OVERFLOW;
        else r.messages.pop_front();
        if (r.messages.empty() && !r.joined.empty() && air().down)
            std::thread([w, connects = r.connects] {
                ::usleep(Radio::kLink * 1000);
                auto file = w.lock();
                if (!file) return;
                Radio& r = radio(*file);
                std::lock_guard lk(r.mu);
                if (r.connects == connects && !r.joined.empty()) interface_down(false);
            }).detach();
        return true;
    });
}

NTSTATUS wifi_ioctl(Call& c, const std::shared_ptr<File>& f, u32 code, u64 in, u32 in_len, u64 out, u32 out_len) {
    const auto done = [&](NTSTATUS s, u64 info) {
        if (s < 0xC0000000) complete_io(c, c.arg(1), c.arg(4), s, info);
        return s;
    };
    if (is(*f, Opened::Android) && code == kForgotten) {
        if (settings_in_front()) show_android("a network is forgotten in Windows");
        return done(st::SUCCESS, 0);
    }
    if (!is(*f, Opened::Adapter)) {
        PN_REFUSED("[wifi] request %x (%u, %u bytes) without an adapter", code, in_len, out_len);
        return st::INVALID_DEVICE_REQUEST;
    }
    Radio& r = radio(*f);
    const bool set = in_len >= 4 && *gp<u32>(in) == 1;
    if (!set) {
        Bytes b;
        std::unique_lock lk(r.mu);
        u64 info = 0;
        if (query(r, code, out_len, b)) {
            PN_INFO("[wifi] %x asked: %zu bytes of %u", code, b.size(), out_len);
            const NTSTATUS s = answer(b, out, out_len, info);
            return done(s, info);
        }
        PN_REFUSED("[wifi] request %x (%u, %u bytes) is not known", code, in_len, out_len);
        return st::INVALID_DEVICE_REQUEST;
    }
    const u32 value = in_len >= 8 ? gp<u32>(in)[1] : 0;
    // Only of these it is said what is set: others bring keys.
    const bool plain = code == 0x12C010 || code == 0x12C334 || code == 0x12C1D4;
    if (plain) PN_INFO("[wifi] %x set to %x", code, value);
    else PN_INFO("[wifi] %x set, %u bytes", code, in_len);
    const bool front = (code == 0x1280F8 || code == 0x1280FC || code == 0x12C1D4) && settings_in_front();
    std::unique_lock lk(r.mu);
    switch (code) {
        case 0x12C010: r.mode = in_len >= 12 ? gp<u32>(in)[2] : value; break;
        case 0x12C334: r.phy = std::min<u32>(value, std::size(kPhys) - 1); break;
        case 0x12C1D4: {
            // WlanSvc sets the switch at its start, too, as it was in the last session, and pntwifi.dll only to what Android
            // has. Anything else is the user's wish, from the settings or the action centre.
            constexpr u64 kStarted = 30'000;
            const bool to = value != 0;
            const bool wish = r.on[r.phy] != to && around().on != to && (front || win32k::now_ms() - r.opened > kStarted);
            r.turn(r.phy, to);
            if (!to) r.unlike = false;
            else if (!around().on) r.asked = wish || (r.unlike && r.asked), r.unlike = true, r.asked_back = air().back;
            tell_soon();
            lk.unlock();
            if (wish) show_android("the switch in Windows");
            break;
        }
        case 0x12C118: r.wanted.assign(gp<char>(in) + 8, std::min<u32>(value, 32)); break;  // DOT11_SSID
        case 0x128018: {  // scan: the answer is there when it is over
            lk.unlock();
            const bool looks = settings_in_front();
            PN_INFO("[wifi] a scan%s", looks ? ", as somebody looks at the networks" : "");
            if (looks) win32k::tell_display("W look");
            std::memset(gp<void>(out), 0, out_len);
            return submit_io(c, f, 0, [out_len](NTSTATUS& s, u64& info, NTSTATUS end) { return s = end, info = out_len, true; });
        }
        case 0x128020:  // reset: from here on nothing is joined
            r.leave();
            break;
        case 0x1280F8: {
            const Around a = around();
            const Network* n = a.here();
            ++r.connects;
            if (!r.joined.empty()) r.left(kByWindows);
            if (n && n->name() == r.wanted) {
                r.joining = false;
                r.association(*n);
            } else if (front) {
                r.wait_for_android(a);
                const u32 wish = r.connects;
                lk.unlock();  // the app may be slow to take the line
                show_android("another network is chosen in Windows");
                keep_looking(f, wish);
                return submit_io(c, f, 0, [w = std::weak_ptr<File>(f), out, out_len](NTSTATUS& s, u64& info, NTSTATUS end) {
                    auto file = w.lock();
                    if (end || !file) return s = end ? end : 0xC0000120, true;
                    Radio& r = radio(*file);
                    std::lock_guard lk(r.mu);
                    r.look();
                    if (r.joining) return false;
                    return connected(out, out_len, info, !r.joined.empty());
                });
            } else {
                // That it failed is said later. wlanmsm.dll frees the record of a request that fails at once, although
                // the thread pool still has its completion.
                lk.unlock();
                const NTSTATUS s = submit_io(c, f, 0, [out, out_len, now = true](NTSTATUS& s, u64& info, NTSTATUS end) mutable {
                    if (std::exchange(now, false)) return false;
                    if (end) return s = end, true;
                    return connected(out, out_len, info, false);
                });
                tell_soon();
                return s;
            }
            break;
        }
        case 0x1280FC:
            if (front && !r.joined.empty()) {
                // The user's "Disconnect", unless Windows asks for a network next, or Android has left this one.
                const Around a = around();
                if (a.here() && a.here()->name() == r.joined)
                    std::thread([w = std::weak_ptr<File>(f), connects = r.connects] {
                        ::usleep(700'000);
                        auto file = w.lock();
                        if (!file) return;
                        {
                            Radio& r = radio(*file);
                            std::lock_guard lk(r.mu);
                            if (r.connects != connects) return;
                        }
                        show_android("the network is left in Windows");
                    }).detach();
            }
            r.joining = false;
            if (!r.joined.empty()) r.left(kByWindows);
            r.left(kOver);
            tell_soon();
            break;
    }
    std::memset(gp<void>(out), 0, out_len);
    return done(st::SUCCESS, out_len);
}

bool wifi_down() { return win32k::now_ms() < air().down; }

bool wifi_apart() {
    const u64 left = air().left;
    return !air().joined && (!left || win32k::now_ms() >= left + kApart);
}

void wifi_new_network(const char* before, const char* now) {
    const auto id = [](const char* line) {  // its number; a network that is not Wi-Fi is none of WlanSvc's
        int n = -1;
        return std::sscanf(line, "wifi %*d %*d %*s %d", &n) == 1 ? n : -1;
    };
    if (air().open && !air().joined && id(now) != id(before)) air().left = win32k::now_ms();
}

// In the session's host: ends what WlanSvc's process did not. That a time is over is known without it (wifi_down, wifi_apart),
// but who waits for a change has to hear of it.
void wifi_host_init() {
    on_death([](const Death& d) {
        u32 who = d.pid;
        if (!air().open.compare_exchange_strong(who, 0)) return;
        air().joined = false, air().left = air().down = 0;  // the next WlanSvc takes a while
        PN_INFO("[wifi] WlanSvc's process has ended");
        ++phone().network;
        phone().changed.notify_all();
    });
    std::thread([] {
        Phone& p = phone();
        for (;;) {
            const u32 seq = p.changed.seq;
            const u64 now = win32k::now_ms(), down = air().down, left = air().left;
            u64 next = now + 3'600'000;
            const auto over = [&](std::atomic<u64>& what, u64 was, u64 at, const char* news) {
                if (now < at) return next = std::min(next, at), false;
                if (!what.compare_exchange_strong(was, 0)) return true;
                PN_INFO("[wifi] %s", news);
                ++p.network;
                p.changed.notify_all();
                return true;
            };
            if (down && over(air().down, down, down, "the interface is up again, though WlanSvc is not ready")) continue;
            if (left && !air().joined && over(air().left, left, left + kApart, "WlanSvc has joined no network")) continue;
            p.changed.wait(seq, next - now);
        }
    }).detach();
}

}  // namespace pn
