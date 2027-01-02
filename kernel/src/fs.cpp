#include "fs.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "boot.hpp"
#include "log.hpp"

namespace pn {

static std::string g_root;
static std::vector<Volume> g_volumes;

// Setup makes partitions of the sizes that a phone's image has; the last one takes what is left. There is no
// limit behind these numbers but the host's file system, which has them all.
constexpr u64 kMiB = 1 << 20;
using Guid = std::array<u8, 16>;
constexpr Guid made_up(u32 number) { return {0x00, 0x54, 0x4E, 0x50, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, static_cast<u8>(number)}; }
struct Partition {
    const char16_t* name;
    char16_t letter;
    char16_t alias;
    u64 size;
    Guid id;
};
// The ids of three partitions are the same on all phones: the boot configuration and UpdateAPI.dll have them.
constexpr Partition kLayout[] = {
    {u"DPP", 0, 0, 8 * kMiB, made_up(1)},
    {u"EFIESP", 0, 0, 64 * kMiB, {0x0a, 0x04, 0x83, 0x81, 0x44, 0x8b, 0x92, 0x45, 0x92, 0xf7, 0xc6, 0xd9, 0xee, 0x05, 0x60, 0xf7}},
    {u"MainOS", u'C', 0, 8192 * kMiB, {0xe2, 0x8c, 0x6b, 0xa7, 0x87, 0x01, 0x13, 0x4c, 0x8f, 0xca, 0x86, 0x51, 0xc9, 0xb0, 0x62, 0x0a}},
    {u"MMOS", 0, 0, 64 * kMiB, {0x57, 0x75, 0xa4, 0x27, 0x43, 0x82, 0x8e, 0x4c, 0x9d, 0x30, 0x84, 0x68, 0x44, 0xc2, 0x9c, 0x52}},
    {u"Data", 0, u'U', 0, made_up(5)}};

void fs_init(const std::string& root, bool host_drive) {
    g_root = root;
    while (g_root.size() > 1 && g_root.back() == '/') g_root.pop_back();
    struct statvfs fs {};
    statvfs(g_root.c_str(), &fs);
    const u64 rest = static_cast<u64>(fs.f_blocks) * fs.f_frsize / kMiB * kMiB;
    u64 at = kMiB;
    std::vector<Volume> disk;
    for (const Partition& p : kLayout) {
        const std::u16string name = p.name, mount = p.letter ? std::u16string{p.letter, u':'} : u"C:\\" + name;
        const u64 size = p.size ? p.size : rest;
        disk.push_back({p.letter, p.alias, static_cast<u32>(disk.size() + 1), p.letter ? g_root : g_root + "/" + narrow(name), name, false,
                        p.letter != 0, mount, p.id, at, size});
        at += size;
    }
    g_volumes.insert(g_volumes.begin(), disk.begin(), disk.end());
    if (!host_drive) return;
    g_volumes.push_back({u'Z', 0, 9, "", u"Android", false, true, u"Z:", made_up(9)});  // has everything, and comes last
    // Not among the drives where nobody may list it, nor for who gives drives of their own.
    if (access("/", R_OK) != 0 || g_volumes.size() > disk.size() + 1) g_volumes.back().listed = false;
}

// Room for the second copy of the partition table at the end.
u64 disk_size() {
    u64 end = 0;
    for (auto& v : g_volumes)
        if (v.size) end = std::max(end, v.start + v.size);
    return end + kMiB;
}

static std::u16string guid_text(const Guid& g) {
    char s[40];
    auto n = [&](int i) { return static_cast<unsigned>(g[i]); };
    std::snprintf(s, sizeof s, "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}", n(3), n(2), n(1), n(0), n(5), n(4), n(7), n(6),
                  n(8), n(9), n(10), n(11), n(12), n(13), n(14), n(15));
    return widen(s);
}
std::u16string Volume::device() const { return u"\\Device\\HarddiskVolume" + widen(std::to_string(number)); }
std::u16string Volume::name() const { return u"Volume" + guid_text(guid); }
std::u16string Volume::interface_name() const {
    char at[20];
    std::snprintf(at, sizeof at, "%016llX", static_cast<unsigned long long>(start));
    return u"STORAGE#Volume#" + guid_text(guid) + u"#" + widen(at) + u"#{53f5630d-b6bf-11d0-94f2-00a0c91efb8b}";
}
std::vector<std::u16string> Volume::links() const {
    std::vector<std::u16string> l;
    if (letter) l.push_back(mount);
    if (alias) l.push_back(std::u16string{alias, u':'});
    l.push_back(name());
    if (size) {
        l.push_back(interface_name());
        l.push_back(u"Harddisk0Partition" + widen(std::to_string(number)));
    }
    return l;
}

const std::vector<Volume>& volumes() { return g_volumes; }

bool add_drive(const std::string& spec) {
    if (spec.size() < 3 || spec[1] != '=' || spec[0] < 'D' || spec[0] > 'Y' || g_volumes.size() >= 3) return false;
    const char16_t letter = static_cast<char16_t>(spec[0]);
    Volume v{letter, 0, static_cast<u32>(g_volumes.size() + 6), spec.substr(2), u"", true, true, {letter, u':'}, {}};
    v.guid = made_up(v.number);
    if (const size_t at = v.host.find('='); at != std::string::npos) {
        v.label = widen(v.host.substr(at + 1));
        v.host.resize(at);
    }
    while (v.host.size() > 1 && v.host.back() == '/') v.host.pop_back();
    if (char real[PATH_MAX]; realpath(v.host.c_str(), real)) v.host = real;
    for (Volume& o : g_volumes)
        if (o.letter == v.letter || o.alias == v.letter) return false;
    g_volumes.push_back(v);
    return true;
}

static bool within(const std::string& host, const std::string& dir) {
    return host.compare(0, dir.size(), dir) == 0 && (host.size() == dir.size() || host[dir.size()] == '/');
}

const Volume* volume_of(const std::string& host) {
    const Volume* best = nullptr;  // the innermost one
    for (auto& v : g_volumes)
        if ((v.letter == u'Z' || !v.host.empty()) && within(host, v.host) && (!best || v.host.size() > best->host.size())) best = &v;
    return best;
}

const Volume* mounted_at(const std::string& host) {
    for (auto& v : g_volumes)
        if (!v.letter && v.host == host) return &v;
    return nullptr;
}

static bool ieq(const std::u16string& a, const std::u16string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char16_t x = a[i], y = b[i];
        if (x >= u'a' && x <= u'z') x -= 32;
        if (y >= u'a' && y <= u'z') y -= 32;
        if (x != y) return false;
    }
    return true;
}

static bool starts_with_i(const std::u16string& s, const std::u16string& prefix) {
    return s.size() >= prefix.size() && ieq(s.substr(0, prefix.size()), prefix);
}

// ... and nothing follows, or a backslash.
static bool names(const std::u16string& s, const std::u16string& prefix) {
    return starts_with_i(s, prefix) && (s.size() == prefix.size() || s[prefix.size()] == u'\\');
}

std::u16string device_path(const std::u16string& path) {
    const std::u16string dos = path.compare(0, 4, u"\\??\\") == 0 ? path.substr(4) : path;
    const Volume* best = nullptr;
    size_t best_len = 0;
    for (auto& v : g_volumes) {
        if (names(dos, v.mount) && v.mount.size() > best_len) best = &v, best_len = v.mount.size();
        if (v.alias) {
            const std::u16string a{v.alias, u':'};
            if (names(dos, a) && a.size() > best_len) best = &v, best_len = a.size();
        }
    }
    return best ? best->device() + dos.substr(best_len) : path;
}

const std::string& fs_root() { return g_root; }

static std::u16string fold(std::u16string s) {
    for (char16_t& c : s)
        if (c >= u'a' && c <= u'z') c -= 32;
    return s;
}

// The names in a directory, until it changes. Most lookups are for files that are not there, and System32 has thousands that
// are: every process reads them when it starts. So they lie one after the other in one piece of memory, and a table by their
// hash says where: with strings in a map it took twice as long, and 400 KB more in every process.
class Listing {
public:
    bool stands(const struct stat& dir) const {
        return settled_ && changed_.tv_sec == dir.st_ctim.tv_sec && changed_.tv_nsec == dir.st_ctim.tv_nsec;
    }
    bool read(const char* dir, const struct stat& sb) {
        timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        changed_ = sb.st_ctim;
        settled_ = (now.tv_sec - changed_.tv_sec) * 1000000000ll + now.tv_nsec - changed_.tv_nsec > 50000000;
        text_.clear();
        table_.clear();
        DIR* d = opendir(dir);
        if (!d) return false;
        size_t count = 0;
        for (; const dirent* e = readdir(d); ++count) {
            text_ += e->d_type == DT_LNK || e->d_type == DT_UNKNOWN ? kLink : kNone;
            text_.append(e->d_name, std::strlen(e->d_name) + 1);
        }
        closedir(d);
        table_.resize(std::bit_ceil(2 * count + 1));  // at least one place stays free: there every search ends
        for (size_t at = 0; at < text_.size(); at += std::strlen(&text_[at]) + 1) {
            const u32 hash = hash_of(&text_[++at]);
            size_t i = hash;
            while (table_[i & (table_.size() - 1)].at) ++i;
            table_[i & (table_.size() - 1)] = {hash, static_cast<u32>(at)};
        }
        return true;
    }
    // comp without regard to case. If two names differ in nothing else, the one that came first. link: it may be one.
    const char* find(const std::string& comp, bool& link) const {
        if (table_.empty()) return nullptr;
        const u32 hash = hash_of(comp.c_str());
        const std::u16string want = fold(widen(comp));
        for (size_t i = hash;; ++i) {
            const Name& n = table_[i & (table_.size() - 1)];
            if (!n.at) return nullptr;
            if (n.hash != hash || fold(widen(&text_[n.at])) != want) continue;
            link |= text_[n.at - 1] == kLink;
            return &text_[n.at];
        }
    }

private:
    static constexpr char kNone = 'f', kLink = 'l';
    struct Name {
        u32 hash = 0, at = 0;  // where it begins in the text; 0: no name
    };
    static u32 hash_of(const char* name) {  // the same for names that are equal without regard to case
        u32 h = 2166136261;
        auto add = [&](char16_t c) { h = (h ^ (c >= u'a' && c <= u'z' ? c - 32 : c)) * 16777619; };
        for (const char* c = name; *c; ++c) {
            if (static_cast<signed char>(*c) >= 0) {
                add(static_cast<char16_t>(*c));
                continue;
            }
            for (char16_t w : widen(c)) add(w);
            break;
        }
        return h;
    }
    timespec changed_{};    // when the host says so: programs can set the time of modification back, as installers do
    bool settled_ = false;  // read long enough after the last change to have it all
    std::string text_;  // for each name a letter that says whether it may be a link, the name, and a 0
    std::vector<Name> table_;
};
static std::mutex g_listings_mu;
static std::unordered_map<std::string, Listing> g_listings;

// Finds the entry of dir whose name matches comp case-insensitively. Sets link if it may be a symbolic link of the host's.
static bool find_entry(const std::string& dir, const std::string& comp, std::string& out, bool& link) {
    struct stat sb;
    std::string exact = dir + "/" + comp;
    if (lstat(exact.c_str(), &sb) == 0) {
        out = comp;
        link |= S_ISLNK(sb.st_mode);
        return true;
    }
    const char* const path = dir.empty() ? "/" : dir.c_str();
    if (stat(path, &sb) != 0) return false;
    std::lock_guard lk(g_listings_mu);
    if (g_listings.size() > 512) g_listings.clear();
    Listing& l = g_listings[dir];
    if (!l.stands(sb) && !l.read(path, sb)) return false;
    const char* name = l.find(comp, link);
    if (!name) return false;
    out = name;
    return true;
}

static bool device_name(const std::u16string& name, std::u16string& dev) {
    static const char16_t* devs[] = {u"NUL", u"CON", u"CONIN$", u"CONOUT$", u"CONERR$", u"Nsi", u"MountPointManager", u"PntSpeaker", u"PntMicrophone", u"PntCamera", u"PntVideo", u"PntAndroid",
                                     u"SecMgr", u"WFPDev", u"WfpAle", u"NXTIPSECDevice", u"IPSECDOSPDevice", u"WMIDataDevice", u"NDIS"};
    for (auto* d : devs) {
        if (ieq(name, d)) {
            dev = d;
            return true;
        }
    }
    return false;
}

// Symbolic links of the host's: no program can make one, but who puts files on a drive can. They may lead to any place on
// the drives, and to no other.
// host: then without links, as the place says who may do what.
static bool leads_out(std::string& host) {
    char real[PATH_MAX];
    if (realpath(host.empty() ? "/" : host.c_str(), real) && volume_of(real)) {
        host = real;
        return false;
    }
    PN_INFO("[file] a link leads out of the drives: %s", host.c_str());
    return true;
}

NTSTATUS resolve_nt_path(const std::u16string& nt_in, ResolvedPath& out, bool allow_res_fallback) {
    out = {};
    std::u16string p = nt_in;
    for (auto& c : p)
        if (c == u'/') c = u'\\';

    const Volume* volume = nullptr;
    std::u16string rel;  // the path within the volume
    auto take = [&](const Volume& v, const std::u16string& s, size_t prefix) {
        volume = &v;
        rel = s.substr(prefix);
        if (rel.empty()) out.volume = &v;
    };

    if (starts_with_i(p, u"\\??\\") || starts_with_i(p, u"\\DosDevices\\") || starts_with_i(p, u"\\GLOBAL??\\")) {
        std::u16string rest = p.substr(p.find(u'\\', 1) + 1);
        std::u16string dev;
        if (names(rest, u"GLOBALROOT")) return resolve_nt_path(rest.substr(10), out, allow_res_fallback);
        if (device_name(rest, dev)) {
            out.device = dev;
            return st::SUCCESS;
        }
        if (names(rest, u"NativeWiFiP")) {  // and an adapter's GUID (nt/wifi.cpp)
            out.device = rest;
            return st::SUCCESS;
        }
        if (starts_with_i(rest, u"ROOT#PNTMOTION#")) {  // exact device checked by motion_open()
            out.device = rest;
            return st::SUCCESS;
        }
        if (ieq(rest, u"PntRil") || ieq(rest, u"WwanProt")) {  // nt/ril.cpp
            out.device = rest;
            return st::SUCCESS;
        }
        if (ieq(rest, u"ROOT#PNTVIB#0000#{825e8fd3-6467-4a5b-abfb-bb010734ff4d}")) {  // nt/haptics.cpp
            out.device = u"PntVib";
            return st::SUCCESS;
        }
        if (starts_with_i(rest, u"PIPE\\")) {  // \\.\pipe\name
            out.device = u"NamedPipe\\" + rest.substr(5);
            return st::SUCCESS;
        }
        if (ieq(rest, u"PhysicalDrive0") || ieq(rest, kDiskInterface)) {
            out.device = u"Harddisk0\\DR0";
            return st::SUCCESS;
        }
        const bool drive = rest.size() >= 2 && rest[1] == u':';
        for (auto& v : g_volumes) {
            if (drive) {
                if (v.letter && names(rest, v.mount)) take(v, rest, v.mount.size());
                else if (v.alias && names(rest, std::u16string{v.alias, u':'})) take(v, rest, 2);
            } else {
                for (const std::u16string& link : v.links())
                    if (names(rest, link)) take(v, rest, link.size());
            }
        }
        if (!volume) {
            if (starts_with_i(rest, u"UNC\\")) return st::OBJECT_PATH_NOT_FOUND;
            return drive ? st::OBJECT_PATH_NOT_FOUND : st::OBJECT_NAME_NOT_FOUND;
        }
    } else if (starts_with_i(p, u"\\SystemRoot")) {
        for (auto& v : g_volumes)
            if (v.letter == u'C') take(v, u"\\Windows" + p.substr(11), 0);
    } else if (starts_with_i(p, u"\\Device\\Harddisk")) {
        for (auto& v : g_volumes) {
            const std::u16string device = v.device(), partition = u"\\Device\\Harddisk0\\Partition" + widen(std::to_string(v.number));
            if (names(p, device)) take(v, p, device.size());
            else if (v.size && names(p, partition)) take(v, p, partition.size());
        }
        if (!volume) {
            if (ieq(p, u"\\Device\\Harddisk0\\DR0") || ieq(p, u"\\Device\\Harddisk0\\Partition0")) {
                out.device = u"Harddisk0\\DR0";
                return st::SUCCESS;
            }
            return st::OBJECT_PATH_NOT_FOUND;
        }
    } else if (starts_with_i(p, u"\\Device\\")) {
        out.device = p.substr(8);
        return st::SUCCESS;
    } else {
        for (auto& v : g_volumes)
            if (v.letter && names(p, v.mount)) take(v, p, v.mount.size());
        if (!volume) return p.size() >= 2 && p[1] == u':' ? st::OBJECT_PATH_NOT_FOUND : st::OBJECT_PATH_SYNTAX_BAD;
    }

    if (rel.find(u'\0') != rel.npos) return st::OBJECT_NAME_INVALID;  // the host would take only what is before it, "C:\\..", say
    // Split into components. ".." ends at the volume's root.
    std::vector<std::u16string> comps;
    size_t i = 0;
    while (i < rel.size()) {
        while (i < rel.size() && rel[i] == u'\\') ++i;
        size_t j = rel.find(u'\\', i);
        if (j == std::u16string::npos) j = rel.size();
        if (j > i) {
            std::u16string c = rel.substr(i, j - i);
            if (c == u"..") {
                if (!comps.empty()) comps.pop_back();
            } else if (c != u".") {
                comps.push_back(c);
            }
        }
        i = j;
    }

    std::string cur = volume->host;
    out.parent_exists = true;
    bool link = false;  // whether there may be one on the way
    // Windows 10 Mobile only ships _Res_1440x2560 UIX asset DLLs and folders. When running at another
    // resolution, fall back to the 1440x2560 asset if the exact <W>x<H> resource does not exist on disk.
    // Only where Windows and its programs are: anybody else's file of such a name is there or it is not.
    const bool has_assets = allow_res_fallback && !(g_config.screen_w == 1440 && g_config.screen_h == 2560) && volume->letter == u'C' &&
                            comps.size() > 1 && (ieq(comps[0], u"Windows") || ieq(comps[0], u"Programs"));
    auto res_fallback = [](const std::string& name, bool last, std::string& alt) -> bool {
        auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
        auto parse_wxh = [&](size_t start, size_t end) -> bool {
            size_t x = name.npos;
            for (size_t idx = start; idx < end; ++idx) {
                if (name[idx] == 'x' || name[idx] == 'X') { x = idx; break; }
            }
            if (x == name.npos) return false;
            size_t wn = x - start, hn = end - (x + 1);
            if (wn < 3 || wn > 4 || hn < 3 || hn > 4) return false;
            for (size_t idx = start; idx < x; ++idx) if (!is_digit(name[idx])) return false;
            for (size_t idx = x + 1; idx < end; ++idx) if (!is_digit(name[idx])) return false;
            return name.substr(start, end - start) != "1440x2560";
        };
        auto ends_dll = [&](const std::string& s) {
            if (s.size() < 4) return false;
            std::string tail = s.substr(s.size() - 4);
            for (char& c : tail) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
            return tail == ".dll";
        };
        if (!last && parse_wxh(0, name.size())) {
            alt = "1440x2560";
            return true;
        }
        if (last && ends_dll(name)) {
            size_t end = name.size() - 4;
            for (size_t start = end > 9 ? end - 9 : 0; start < end; ++start) {
                if (parse_wxh(start, end)) {
                    alt = name.substr(0, start) + "1440x2560" + name.substr(end);
                    return true;
                }
            }
        }
        return false;
    };
    for (size_t k = 0; k < comps.size(); ++k) {
        std::string name = narrow(comps[k]);
        std::string real;
        std::string alt;
        std::string dir = cur.empty() ? "/" : cur;
        bool last = k + 1 == comps.size();
        if (find_entry(dir == "/" ? "" : cur, name, real, link)) {
            cur = cur + "/" + real;
        } else if (has_assets && res_fallback(name, last, alt) && find_entry(dir == "/" ? "" : cur, alt, real, link)) {
            PN_INFO("[fs] res fallback %s -> %s", name.c_str(), real.c_str());
            cur = cur + "/" + real;
        } else {
            if (!last) {
                out.parent_exists = false;
                out.host = cur + "/" + name;
                return st::OBJECT_PATH_NOT_FOUND;
            }
            if (link && leads_out(cur)) return st::ACCESS_DENIED;
            cur = cur + "/" + name;
            out.host = cur;
            out.exists = false;
            return st::SUCCESS;
        }
    }
    if (link && leads_out(cur)) return st::ACCESS_DENIED;
    if (cur.empty()) cur = "/";
    struct stat sb;
    out.host = cur;
    out.exists = stat(cur.c_str(), &sb) == 0;
    out.mount_point = mounted_at(cur) && volume->host != cur;
    return st::SUCCESS;
}

std::u16string path_in_volume(const std::string& host) {
    const Volume* v = volume_of(host);
    if (!v) return {};
    std::u16string w = widen(host.substr(v->host.size()));
    for (auto& c : w)
        if (c == u'/') c = u'\\';
    return w.empty() ? u"\\" : w;
}

std::string path_on_c(const std::u16string& path) {
    ResolvedPath r;
    resolve_nt_path(u"\\??\\C:" + path, r);
    return r.host;
}

void make_folder_on_c(const std::u16string& path) {
    for (size_t end = path.find(u'\\', 1);; end = path.find(u'\\', end + 1)) {
        ::mkdir(path_on_c(path.substr(0, end)).c_str(), 0755);
        if (end == std::u16string::npos) return;
    }
}

std::u16string host_to_dos(const std::string& host) {
    const Volume* v = volume_of(host);
    if (!v) return {};
    const std::u16string path = path_in_volume(host);
    return path.size() == 1 && !v->letter ? v->mount : v->mount + path;
}

}  // namespace pn
