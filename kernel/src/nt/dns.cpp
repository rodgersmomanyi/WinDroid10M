// A name server for the programs in here. Android keeps its name servers to itself and answers
// through its resolver, so that is given the questions Windows' resolver sends. Not with getaddrinfo:
// in a static program it does not know of Android's resolver and asks a name server at 0.0.0.0.
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <vector>

#include "../log.hpp"
#include "netguard.hpp"
#include "nsi.hpp"

namespace pn {

namespace {

struct Question {
    int sock;
    sockaddr_in from;
    std::string packet;
};

void put16(std::string& s, u32 v) { s.push_back(static_cast<char>(v >> 8)), s.push_back(static_cast<char>(v)); }

void put_name(std::string& s, const std::string& name) {
    for (size_t i = 0; i < name.size();) {
        size_t j = std::min(name.find('.', i), name.size());
        if (j > i && j - i < 64) {
            s.push_back(static_cast<char>(j - i));
            s.append(name, i, j - i);
        }
        i = j + 1;
    }
    s.push_back(0);
}

// Android's resolver, on its socket: one command, and the answer piece by piece. Numbers are big-endian.
class Resolver {
public:
    explicit Resolver(const std::string& command) : sock_(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)) {
        timeval limit{15, 0};
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
        sockaddr_un to{};
        to.sun_family = AF_UNIX;
        std::strcpy(to.sun_path, "/dev/socket/dnsproxyd");
        const ssize_t size = static_cast<ssize_t>(command.size() + 1);  // the zero belongs to it
        ok_ = sock_ >= 0 && ::connect(sock_, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0 && ::send(sock_, command.c_str(), size, MSG_NOSIGNAL) == size;
    }
    ~Resolver() {
        if (sock_ >= 0) ::close(sock_);
    }
    Resolver(const Resolver&) = delete;
    Resolver& operator=(const Resolver&) = delete;

    bool bytes(void* at, size_t n) {
        for (size_t got = 0; ok_ && got < n;) {
            ssize_t k = ::recv(sock_, static_cast<char*>(at) + got, n - got, 0);
            if (k <= 0 && !(k < 0 && errno == EINTR)) ok_ = false;
            if (k > 0) got += static_cast<size_t>(k);
        }
        return ok_;
    }
    bool number(u32& v) { return bytes(&v, 4) && (v = ntohl(v), true); }
    // A length, and as many bytes
    bool data(std::string& out) {
        u32 size = 0;
        if (!number(size) || size > 65535) return ok_ = false;
        out.resize(size);
        return bytes(out.data(), size);
    }

private:
    int sock_;
    bool ok_;
};

// Hands the packet to the resolver as it is, from Android 10 on: "resnsend <network> <flags> <base64>", answered by a code (or
// -errno) and the reply. An older one says "500 Command not recognized", which is a length here that no reply has.
bool ask_android(const std::string& packet, std::string& reply) {
    std::string line = "resnsend 0 0 ";
    static const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < packet.size(); i += 3) {
        u32 v = 0;
        size_t n = std::min<size_t>(3, packet.size() - i);
        for (size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? static_cast<u8>(packet[i + k]) : 0);
        for (size_t k = 0; k < 4; ++k) line += k <= n ? kDigits[v >> (18 - 6 * k) & 63] : '=';
    }
    Resolver r(line);
    u32 code = 0;
    if (!r.number(code) || static_cast<i32>(code) < 0 || !r.data(reply) || reply.size() < 12) return false;
    reply.replace(0, 2, packet, 0, 2);
    return true;
}

// What getaddrinfo and getnameinfo of a program of Android's say to the resolver, and the only thing that Android 8 and 9 understand.
// The answer begins with a code in letters.
constexpr int kAnswered = 222;

bool answered(Resolver& r, int& error) {
    char code[4];
    if (!r.bytes(code, 4)) return error = EAI_AGAIN, false;
    if (std::strtol(std::string(code, 3).c_str(), nullptr, 10) == kAnswered) return true;
    std::string why;
    error = EAI_FAIL;
    if (r.data(why) && why.size() == 4) std::memcpy(&error, why.data(), 4);
    return false;
}

// "getaddrinfo <name> <service> <flags> <family> <type> <protocol> <network>": for each address a 1 and a struct addrinfo, then a 0
int addresses(const std::string& name, int family, std::vector<std::string>& out) {
    // Of the characters that would make another command of it, a host's name has none.
    for (char c : name)
        if (static_cast<u8>(c) <= ' ' || std::strchr("\"'\\^", c)) return EAI_NONAME;
    if (name.empty()) return EAI_NONAME;
    Resolver r("getaddrinfo " + name + " ^ 0 " + std::to_string(family) + " " + std::to_string(SOCK_STREAM) + " 0 0");
    int error = 0;
    if (!answered(r, error)) return error;
    for (u32 more = 0; r.number(more);) {
        if (!more) return 0;
        u32 flags_family_type_protocol[4];
        std::string address, other_name;
        for (u32& v : flags_family_type_protocol) r.number(v);
        if (!r.data(address) || !r.data(other_name)) break;
        out.push_back(address);
    }
    return EAI_AGAIN;
}

// "gethostbyaddr <address> <length> <family> <network>": a struct hostent, the name first
std::string name_of(const in_addr& address) {
    char text[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &address, text, sizeof text);
    Resolver r("gethostbyaddr " + std::string(text) + " 4 " + std::to_string(AF_INET) + " 0");
    int error = 0;
    std::string name;
    if (!answered(r, error) || !r.data(name)) return {};
    return name.substr(0, name.find('\0'));
}

void* answer(void* arg) {
    Question* q = static_cast<Question*>(arg);
    const std::string& p = q->packet;
    size_t at = 12;
    std::string name;
    while (at < p.size() && p[at]) {
        u8 n = static_cast<u8>(p[at]);
        if (n > 63 || at + 1 + n >= p.size()) break;
        if (!name.empty()) name += '.';
        name.append(p, at + 1, n);
        at += 1 + n;
    }
    if (at + 5 <= p.size()) {
        u32 type = static_cast<u8>(p[at + 1]) << 8 | static_cast<u8>(p[at + 2]);
        size_t end = at + 5;
        std::string whole;
        if (!offline(nullptr) && ask_android(p, whole)) {
            PN_INFO("[net] name %s type %u: %zu bytes, code %u", name.c_str(), type, whole.size(), static_cast<u8>(whole[3]) & 15);
            sendto(q->sock, whole.data(), whole.size(), 0, reinterpret_cast<sockaddr*>(&q->from), sizeof q->from);
            delete q;
            return nullptr;
        }
        std::string records;
        u32 count = 0, rcode = 0;
        auto record = [&](u32 t, const std::string& data) {
            put16(records, 0xC00C);  // the name of the question
            put16(records, t);
            put16(records, 1);
            put16(records, 0);
            put16(records, 60);  // seconds to keep it
            put16(records, static_cast<u32>(data.size()));
            records += data;
            ++count;
        };
        if (offline(nullptr)) {
            rcode = 2;
        } else if (type == 1 || type == 28) {
            const int family = type == 1 ? AF_INET : AF_INET6;
            std::vector<std::string> found;
            int rc = addresses(name, family, found);
            if (rc == 0) {
                for (const std::string& a : found) {
                    if (count == 16) break;
                    if (type == 1 && a.size() >= sizeof(sockaddr_in)) record(1, a.substr(offsetof(sockaddr_in, sin_addr), 4));
                    if (type == 28 && a.size() >= sizeof(sockaddr_in6)) record(28, a.substr(offsetof(sockaddr_in6, sin6_addr), 16));
                }
            } else if (rc == EAI_NONAME || rc == EAI_NODATA) {
                // The name may still have an address of the other kind; then there is just no answer.
                found.clear();
                if (addresses(name, type == 1 ? AF_INET6 : AF_INET, found) != 0) rcode = 3;
            } else {
                rcode = 2;
            }
        } else if (type == 12) {
            unsigned b[4];
            in_addr address{};
            if (std::sscanf(name.c_str(), "%u.%u.%u.%u.in-addr", &b[3], &b[2], &b[1], &b[0]) == 4) {
                address.s_addr = htonl(b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]);
                std::string d;
                if (ntohl(address.s_addr) == kNameServer) put_name(d, "android");
                else if (std::string host = name_of(address); !host.empty()) put_name(d, host);
                if (d.empty()) rcode = 3;
                else record(12, d);
            } else {
                rcode = 3;
            }
        }
        std::string r = p.substr(0, 2);
        put16(r, 0x8080 | (static_cast<u8>(p[2]) & 1) << 8 | rcode);
        put16(r, 1);
        put16(r, count);
        put16(r, 0);
        put16(r, 0);
        r.append(p, 12, end - 12);
        r += records;
        PN_INFO("[net] name %s type %u: %u answers, code %u", name.c_str(), type, count, rcode);
        sendto(q->sock, r.data(), r.size(), 0, reinterpret_cast<sockaddr*>(&q->from), sizeof q->from);
    }
    delete q;
    return nullptr;
}

void* serve(void* arg) {
    int sock = static_cast<int>(reinterpret_cast<intptr_t>(arg));
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    char buf[1500];
    for (;;) {
        sockaddr_in from{};
        socklen_t len = sizeof from;
        ssize_t n = recvfrom(sock, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &len);
        if (n < 17) continue;
        auto* q = new Question{sock, from, std::string(buf, static_cast<size_t>(n))};
        pthread_t t;  // one that takes long holds up nobody else
        if (pthread_create(&t, &attr, answer, q) != 0) delete q;
    }
    return nullptr;
}

}  // namespace

u16 name_server_port() {
    static const u16 port = [] {
        int s = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof a;
        if (s < 0 || ::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return u16{53};
        getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
        pthread_t t;
        if (pthread_create(&t, nullptr, serve, reinterpret_cast<void*>(static_cast<intptr_t>(s))) == 0) pthread_detach(t);
        return ntohs(a.sin_port);
    }();
    return port;
}

}  // namespace pn
