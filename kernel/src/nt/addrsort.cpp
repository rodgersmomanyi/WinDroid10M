// SIO_ADDRESS_LIST_SORT: RFC 6724, section 6. Which address of ours would talk to a destination is asked of the host, by
// connecting a datagram socket, which sends nothing.
#include "addrsort.hpp"

#include <netinet/in.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <numeric>

#include "../log.hpp"
#include "../nt.hpp"
#include "../phone.hpp"

namespace pn {
namespace {

// The policy table of section 2.1.
struct Policy {
    u8 prefix[16];
    int bits, precedence, label;
};
constexpr Policy kPolicies[] = {
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 128, 50, 0},  // ::1
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF}, 96, 35, 4},        // IPv4
    {{}, 96, 1, 3},                                                 // IPv4 compatible
    {{0x20, 0x01}, 32, 5, 5},                                       // Teredo
    {{0x20, 0x02}, 16, 30, 2},                                      // 6to4
    {{0x3F, 0xFE}, 16, 1, 12},                                      // 6bone
    {{0xFE, 0xC0}, 10, 1, 11},                                      // site-local
    {{0xFC}, 7, 3, 13},                                             // unique local
    {{}, 0, 40, 1},
};

int common_bits(const u8* a, const u8* b, int limit) {
    for (int i = 0; i < limit; ++i)
        if ((a[i / 8] ^ b[i / 8]) & (0x80 >> i % 8)) return i;
    return limit;
}

// All rules compare IPv6 addresses.
in6_addr v6_of(const sockaddr_storage& a) {
    if (a.ss_family == AF_INET6) return reinterpret_cast<const sockaddr_in6&>(a).sin6_addr;
    in6_addr r{};
    r.s6_addr[10] = r.s6_addr[11] = 0xFF;
    std::memcpy(r.s6_addr + 12, &reinterpret_cast<const sockaddr_in&>(a).sin_addr, 4);
    return r;
}

const Policy& policy_of(const in6_addr& a) {
    return *std::find_if(std::begin(kPolicies), std::end(kPolicies),
                         [&](const Policy& p) { return common_bits(a.s6_addr, p.prefix, p.bits) == p.bits; });
}

int scope_of(const in6_addr& a) {
    constexpr int kLink = 2, kSite = 5, kGlobal = 14;
    const u8* b = a.s6_addr;
    if (IN6_IS_ADDR_V4MAPPED(&a)) return b[12] == 127 || (b[12] == 169 && b[13] == 254) ? kLink : kGlobal;
    if (b[0] == 0xFF) return b[1] & 15;
    if (IN6_IS_ADDR_LINKLOCAL(&a) || IN6_IS_ADDR_LOOPBACK(&a)) return kLink;
    return IN6_IS_ADDR_SITELOCAL(&a) ? kSite : kGlobal;
}

// 2000::/3, what IPv6 has for the internet. Not in it: a network's own addresses, and 64:ff9b::/96, IPv4 by way of the operator.
bool on_the_internet(const in6_addr& a) { return (a.s6_addr[0] & 0xE0) == 0x20; }

bool v6_is_silent() {
    return win32k::session_has(win32k::SLOT_PHONE) && phone().v6_silent == phone().network + 1;
}

struct Candidate {
    in6_addr to{}, from{};
    bool reachable = false;
};

Candidate candidate(const sockaddr_storage& a) {
    Candidate c;
    c.to = v6_of(a);
    sockaddr_storage to = a;
    socklen_t len = a.ss_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
    if (IN6_IS_ADDR_V4MAPPED(&c.to)) {  // also where the host has no IPv6
        sockaddr_in v4{};
        v4.sin_family = AF_INET;
        std::memcpy(&v4.sin_addr, c.to.s6_addr + 12, 4);
        std::memcpy(&to, &v4, len = sizeof v4);
    }
    reinterpret_cast<sockaddr_in&>(to).sin_port = htons(9);  // at the same place in both
    int s = ::socket(to.ss_family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (s < 0) return c;
    sockaddr_storage from{};
    socklen_t n = sizeof from;
    c.reachable = ::connect(s, reinterpret_cast<sockaddr*>(&to), len) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&from), &n) == 0;
    ::close(s);
    if (c.reachable) c.from = v6_of(from);
    return c;
}

bool better(const Candidate& a, const Candidate& b) {
    if (a.reachable != b.reachable) return a.reachable;  // rule 1
    const Policy &pa = policy_of(a.to), &pb = policy_of(b.to);
    int sa = scope_of(a.to), sb = scope_of(b.to);
    if (a.reachable) {
        bool scope_a = sa == scope_of(a.from), scope_b = sb == scope_of(b.from);
        if (scope_a != scope_b) return scope_a;  // rule 2
        bool label_a = pa.label == policy_of(a.from).label, label_b = pb.label == policy_of(b.from).label;
        if (label_a != label_b) return label_a;  // rule 5
    }
    if (pa.precedence != pb.precedence) return pa.precedence > pb.precedence;  // rule 6
    if (sa != sb) return sa < sb;                                              // rule 8
    if (a.reachable && !IN6_IS_ADDR_V4MAPPED(&a.to) && !IN6_IS_ADDR_V4MAPPED(&b.to))
        return common_bits(a.to.s6_addr, a.from.s6_addr, 64) > common_bits(b.to.s6_addr, b.from.s6_addr, 64);  // rule 9
    return false;  // rule 10: as they came
}

}  // namespace

std::vector<unsigned> address_order(const std::vector<sockaddr_storage>& list) {
    std::vector<Candidate> c;
    for (auto& a : list) c.push_back(candidate(a));
    if (v6_is_silent())  // rule 1 again: "known to be unreachable"
        for (Candidate& one : c) one.reachable &= !on_the_internet(one.to);
    std::vector<unsigned> order(list.size());
    std::iota(order.begin(), order.end(), 0u);
    // Rule 9 does not compare everything with everything, so "better" is no strict order for std::sort; the lists are short.
    for (size_t i = 1; i < order.size(); ++i)
        for (size_t j = i; j > 0 && better(c[order[j]], c[order[j - 1]]); --j) std::swap(order[j], order[j - 1]);
    return order;
}

void connection_ended(const sockaddr_storage& to, int error) {
    if (to.ss_family != AF_INET6 || !on_the_internet(reinterpret_cast<const sockaddr_in6&>(to).sin6_addr)) return;
    if (error && error != ETIMEDOUT && error != EHOSTUNREACH) return;
    if (!win32k::session_has(win32k::SLOT_PHONE) || v6_is_silent() == (error != 0)) return;
    phone().v6_silent = error ? phone().network + 1 : 0;
    PN_INFO("[net] IPv6 %s", error ? "gives no answer in this network: IPv4 first" : "answers again");
}

}  // namespace pn
