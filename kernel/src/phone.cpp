#include "phone.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "nt/motion.hpp"
#include "nt/power.hpp"
#include "nt/wifi.hpp"

namespace pn {

static void sim_line(const char* text) {
    u32 count = 0;
    int at = 0, used = 0;
    if (std::sscanf(text, "%u%n", &count, &at) != 1 || count > kSlots) return;
    Sim sims[kSlots]{};
    for (u32 i = 0; i < count; ++i, at += used) {
        u32 service, roaming, bars, radio;
        char network[8], name[200];
        if (std::sscanf(text + at, "%u %u %u %u %7s %199s%n", &service, &roaming, &bars, &radio, network, name, &used) != 6) return;
        Sim& s = sims[i];
        s.there = true, s.service = service != 0, s.roaming = roaming != 0;
        s.bars = std::min(bars, 5u), s.radio = radio;
        if (network[0] != '-') std::strcpy(s.network, network);
        std::string bytes;
        unsigned c;
        for (const char* h = name; h[0] && h[1] && std::sscanf(h, "%2x", &c) == 1; h += 2) bytes += static_cast<char>(c);
        const std::u16string wide = widen(bytes);
        std::copy_n(wide.begin(), std::min(wide.size(), std::size(s.name) - 1), s.name);
    }
    Phone& p = phone();
    {
        win32k::UserGuard g;
        if (std::memcmp(p.sims, sims, sizeof sims) == 0) return;
        std::memcpy(p.sims, sims, sizeof sims);
    }
    // Which operator it is stays out of the log.
    PN_INFO("[phone] %u SIM cards", count);
    for (u32 i = 0; i < count; ++i)
        PN_INFO("[phone] SIM card %u: %s, %u bars, radio %u", i + 1, sims[i].service ? sims[i].roaming ? "roaming" : "in service" : "no service", sims[i].bars, sims[i].radio);
    p.changed.notify_all();
}

bool phone_line(const std::string& line) {
    if (line.size() < 2 || line[1] != ' ') return false;
    const char* text = line.c_str() + 2;
    Phone& p = phone();
    switch (line[0]) {
        case 'M':
            motion_line(line);
            return true;
        case 'B': {
            i32 percent, plugged, charging;
            if (std::sscanf(text, "%d %d %d", &percent, &plugged, &charging) == 3) power_battery(percent, plugged, charging);
            return true;
        }
        case 'N': {
            win32k::UserGuard g;
            if (line.size() - 2 >= sizeof p.network_line || std::strcmp(p.network_line, text) == 0) return true;
            wifi_new_network(p.network_line, text);
            std::strcpy(p.network_line, text);
            ++p.network;
            break;
        }
        case 'Z': {
            win32k::UserGuard g;
            if (line.size() - 2 >= sizeof p.place) return true;
            std::strcpy(p.place, text);
            ++p.zone;
            break;
        }
        case 'W':  // it logs what may be said of it
            if (wifi_line(text)) p.changed.notify_all();
            return true;
        case 'C':
            sim_line(text);
            return true;
        default: return false;
    }
    PN_INFO("[phone] %s", line.c_str());
    p.changed.notify_all();
    return true;
}

}  // namespace pn
